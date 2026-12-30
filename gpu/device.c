#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "device.h"
#ifdef ZIRAN_GPU
#include "vulkan.h"
#include <dlfcn.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* C libraries before glibc 2.34 keep dlopen in a library of its own, and static
 * programs have none. The compiler still links there; gpu_open then says why it cannot
 * work. */
extern __typeof__(dlopen) dlopen __attribute__((weak));
extern __typeof__(dlsym) dlsym __attribute__((weak));
extern __typeof__(dlerror) dlerror __attribute__((weak));

enum {
  FAMILIES = 16,
  QUERIES = 256, /* timestamps of one query pool */
  SETS = 256,    /* dispatches of one descriptor pool */
  WAIT_SECONDS = 60
};

struct GpuBuffer {
  GpuBuffer *next, **link;
  VkBuffer buffer;
  VkDeviceMemory memory;
  size_t bytes;
  unsigned char *mapped;
};

struct GpuProgram {
  GpuProgram *next;
  const GpuShader *shader;
  VkPipelineLayout layout;
  VkPipeline pipeline;
};

/* Memory both sides can reach. Its blocks are reused after every gpu_submit. */
typedef struct {
  GpuBuffer **blocks;
  size_t *used;
  size_t count, capacity, current;
  uint32_t preferred, avoided; /* memory properties */
} Staging;

typedef struct {
  void *data;
  const unsigned char *from;
  size_t bytes;
} Reading;

/* A growing list of handles. */
typedef struct {
  uint64_t *items;
  size_t count, capacity;
} Handles;

struct GpuDevice {
  char error[GPU_REASON];
  int failed;
  int hung; /* the GPU may still use everything, so nothing can be destroyed */
  GpuInfo info;
  uint32_t subgroup_required; /* set the size in every pipeline that uses subgroups */
  uint32_t clock_bits;
  double clock_period;
  VkPhysicalDeviceMemoryProperties memory;
  VkPhysicalDevice physical;
  VkInstance instance;
  VkDevice device;
  VkQueue queue;
  uint32_t family;
  VkCommandPool commands;
  VkCommandBuffer command;
  VkFence fence;
  VkDescriptorSetLayout layouts[GPU_BUFFERS + 1];
  GpuBuffer *buffers;
  GpuBuffer *released; /* once the recorded steps have run */
  GpuProgram *programs;
  Staging up, down;
  Reading *readings;
  size_t reading_count, reading_capacity;
  Handles sets; /* descriptor pools */
  size_t set_count;
  Handles clocks; /* query pools */
  size_t *marks;  /* the stage that starts at each timestamp */
  size_t mark_count, mark_capacity;
  GpuTiming *timings;
  size_t timing_count, timing_capacity;
  const char *stage;
  int recording, together, group_started;

#define DECLARE(result, name, parameters) result(*name) parameters;
  VULKAN_GLOBAL_FUNCTIONS(DECLARE)
  VULKAN_INSTANCE_FUNCTIONS(DECLARE)
  VULKAN_DEVICE_FUNCTIONS(DECLARE)
#undef DECLARE
};

static uint64_t now(void) {
  struct timespec time;
  clock_gettime(CLOCK_MONOTONIC, &time);
  return (uint64_t)time.tv_sec * 1000000000 + (uint64_t)time.tv_nsec;
}

void gpu_fail(GpuDevice *d, const char *format, ...) {
  if (d->failed) {
    return;
  }
  d->failed = 1;
  va_list arguments;
  va_start(arguments, format);
  vsnprintf(d->error, sizeof d->error, format, arguments);
  va_end(arguments);
}

/* Returns whether a Vulkan call worked, and fails the device otherwise. */
static int check(GpuDevice *d, VkResult result, const char *action) {
  if (result == VK_SUCCESS) {
    return 1;
  }
  const char *reason = NULL;
  switch (result) {
  case VK_ERROR_OUT_OF_HOST_MEMORY:
    reason = "this computer has no memory left";
    break;
  case VK_ERROR_OUT_OF_DEVICE_MEMORY:
    reason = "the GPU has no memory left";
    break;
  case VK_ERROR_DEVICE_LOST:
    reason = "the driver stopped the GPU's work, which may have run too long";
    break;
  case VK_ERROR_INITIALIZATION_FAILED:
    reason = "the driver could not start";
    break;
  case VK_ERROR_FEATURE_NOT_PRESENT:
    reason = "the driver lacks a required Vulkan 1.3 feature";
    break;
  case VK_ERROR_INCOMPATIBLE_DRIVER:
    reason = "no Vulkan driver for a GPU is installed";
    break;
  }
  if (reason) {
    gpu_fail(d, "cannot %s: %s", action, reason);
  } else {
    gpu_fail(d, "cannot %s: Vulkan error %d", action, (int)result);
  }
  return 0;
}

/* Makes room for one more item of a growing array. */
static int grow(GpuDevice *d, void *items, size_t count, size_t *capacity,
                size_t item) {
  if (count < *capacity) {
    return 1;
  }
  size_t wanted = *capacity ? *capacity * 2 : 16;
  void *old;
  memcpy(&old, items, sizeof old);
  void *larger = realloc(old, wanted * item);
  if (!larger) {
    gpu_fail(d, "this computer has no memory left");
    return 0;
  }
  memcpy(items, &larger, sizeof larger);
  *capacity = wanted;
  return 1;
}

static size_t timing(GpuDevice *d, const char *name) {
  for (size_t i = 0; i < d->timing_count; i++) {
    if (!strcmp(d->timings[i].name, name)) {
      return i;
    }
  }
  if (!grow(d, &d->timings, d->timing_count, &d->timing_capacity, sizeof *d->timings)) {
    return SIZE_MAX;
  }
  d->timings[d->timing_count] = (GpuTiming){.name = name};
  return d->timing_count++;
}

static void add_host_time(GpuDevice *d, const char *name, uint64_t start,
                          uint32_t runs) {
  uint64_t elapsed = now() - start;
  size_t stage = timing(d, name);
  if (stage != SIZE_MAX) {
    d->timings[stage].host_ns += elapsed;
    d->timings[stage].runs += runs;
  }
}

const GpuTiming *gpu_timings(const GpuDevice *d, size_t *count) {
  *count = d->timing_count;
  return d->timings;
}

const GpuInfo *gpu_info(const GpuDevice *d) {
  return &d->info;
}

const char *gpu_error(const GpuDevice *d) {
  return d->failed ? d->error : NULL;
}

/* Finds `part` in `text`, ignoring the case of ASCII letters. */
static int contains(const char *text, const char *part) {
  for (;; text++) {
    size_t i = 0;
    while (part[i]) {
      unsigned char a = (unsigned char)text[i], b = (unsigned char)part[i];
      a = a >= 'A' && a <= 'Z' ? a + 32 : a;
      b = b >= 'A' && b <= 'Z' ? b + 32 : b;
      if (a != b) {
        break;
      }
      i++;
    }
    if (!part[i]) {
      return 1;
    }
    if (!*text) {
      return 0;
    }
  }
}

static int load_library(GpuDevice *d) {
  if (!dlopen || !dlsym || !dlerror) {
    gpu_fail(d, "this ziran-compile was linked without dynamic loading, which "
                "libvulkan.so.1 needs");
    return 0;
  }
  void *library = dlopen("libvulkan.so.1", RTLD_NOW | RTLD_LOCAL);
  if (!library) {
    const char *reason = dlerror();
    gpu_fail(d, "cannot load the Vulkan library: %s",
             reason ? reason : "libvulkan.so.1 is missing");
    return 0;
  }
  VkFunction (*lookup)(VkInstance, const char *);
  void *symbol = dlsym(library, "vkGetInstanceProcAddr");
  memcpy(&lookup, &symbol, sizeof lookup);
  if (!lookup) {
    gpu_fail(d, "libvulkan.so.1 has no vkGetInstanceProcAddr");
    return 0;
  }
#define LOAD(result, name, parameters)                                                 \
  d->name = (result(*) parameters)lookup(d->instance, #name);                          \
  if (!d->name) {                                                                      \
    gpu_fail(d, "the Vulkan library has no " #name);                                   \
    return 0;                                                                          \
  }
  VULKAN_GLOBAL_FUNCTIONS(LOAD)
  uint32_t version = 0;
  if (!check(d, d->vkEnumerateInstanceVersion(&version), "read the Vulkan version")) {
    return 0;
  }
  if (version < VK_VERSION_1_3) {
    gpu_fail(d, "libvulkan.so.1 offers Vulkan %u.%u and compiling needs 1.3",
             version >> 22 & 0x7f, version >> 12 & 0x3ff);
    return 0;
  }
  VkApplicationInfo application = {.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
                                   .pApplicationName = "ziran",
                                   .apiVersion = VK_VERSION_1_3};
  VkInstanceCreateInfo create = {.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
                                 .pApplicationInfo = &application};
  if (!check(d, d->vkCreateInstance(&create, NULL, &d->instance), "start Vulkan")) {
    d->instance = NULL;
    return 0;
  }
  VULKAN_INSTANCE_FUNCTIONS(LOAD)
#undef LOAD
  return 1;
}

typedef struct {
  VkPhysicalDevice physical;
  GpuInfo info;
  uint32_t family, clock_bits, subgroup_required;
  float clock_period;
} Candidate;

/* Prefers a queue without graphics, which does not compete with the desktop. */
static int choose_queue(GpuDevice *d, Candidate *c) {
  VkQueueFamilyProperties families[FAMILIES];
  uint32_t count = FAMILIES;
  d->vkGetPhysicalDeviceQueueFamilyProperties(c->physical, &count, families);
  int best = -1;
  for (uint32_t i = 0; i < count; i++) {
    if (!(families[i].queueFlags & VK_QUEUE_COMPUTE_BIT) || !families[i].queueCount) {
      continue;
    }
    int score = !(families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) * 2 +
                (families[i].timestampValidBits != 0);
    if (score > best) {
      best = score;
      c->family = i;
      c->clock_bits = families[i].timestampValidBits;
    }
  }
  return best >= 0;
}

/* Reads what a device can do. Returns why it cannot compile, or NULL. */
static const char *inspect(GpuDevice *d, Candidate *c, uint32_t version) {
  if (version < VK_VERSION_1_3) {
    return "its driver is older than Vulkan 1.3";
  }
  VkPhysicalDeviceDriverProperties driver = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES};
  VkPhysicalDeviceSubgroupProperties subgroup = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_PROPERTIES, .pNext = &driver};
  VkPhysicalDeviceVulkan13Properties recent = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_PROPERTIES,
      .pNext = &subgroup};
  VkPhysicalDeviceProperties2 properties = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &recent};
  d->vkGetPhysicalDeviceProperties2(c->physical, &properties);
  const VkPhysicalDeviceLimits *limits = &properties.properties.limits;
  snprintf(c->info.driver, sizeof c->info.driver, "%.100s %.150s", driver.driverName,
           driver.driverInfo);
  uint32_t size = limits->maxComputeWorkGroupInvocations;
  if (limits->maxComputeWorkGroupSize[0] < size) {
    size = limits->maxComputeWorkGroupSize[0];
  }
  c->info.subgroup_size = subgroup.subgroupSize;
  c->info.group_count = limits->maxComputeWorkGroupCount[0];
  c->info.group_size = size;
  c->info.shared_bytes = limits->maxComputeSharedMemorySize;
  c->info.buffer_bytes = limits->maxStorageBufferRange;
  if (recent.maxBufferSize < c->info.buffer_bytes) {
    c->info.buffer_bytes = recent.maxBufferSize;
  }
  c->clock_period = limits->timestampPeriod;
  VkPhysicalDeviceMemoryProperties memory;
  d->vkGetPhysicalDeviceMemoryProperties(c->physical, &memory);
  for (uint32_t i = 0; i < memory.memoryHeapCount; i++) {
    if ((memory.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) &&
        memory.memoryHeaps[i].size > c->info.memory_bytes) {
      c->info.memory_bytes = memory.memoryHeaps[i].size;
    }
  }
  if (!choose_queue(d, c)) {
    return "it runs no compute shaders";
  }
  uint32_t operations =
      VK_SUBGROUP_FEATURE_BASIC_BIT | VK_SUBGROUP_FEATURE_ARITHMETIC_BIT |
      VK_SUBGROUP_FEATURE_BALLOT_BIT | VK_SUBGROUP_FEATURE_SHUFFLE_BIT;
  if (!(subgroup.supportedStages & VK_SHADER_STAGE_COMPUTE_BIT) ||
      (subgroup.supportedOperations & operations) != operations) {
    return "its compute shaders lack subgroup operations";
  }
  /* A driver with one size need not let a shader ask for it. */
  if (recent.minSubgroupSize != recent.maxSubgroupSize) {
    if (!(recent.requiredSubgroupSizeStages & VK_SHADER_STAGE_COMPUTE_BIT)) {
      return "its subgroup size varies and cannot be fixed";
    }
    c->subgroup_required = subgroup.subgroupSize;
  }
  if (limits->maxPerStageDescriptorStorageBuffers < GPU_BUFFERS) {
    return "its shaders reach too few buffers";
  }
  return NULL;
}

/* Returns a preference among devices, 0 for software. */
static int rank(int32_t type) {
  switch (type) {
  case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU:
    return 4;
  case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU:
    return 3;
  case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU:
    return 2;
  case VK_PHYSICAL_DEVICE_TYPE_CPU:
    return 0;
  }
  return 1;
}

/* Adds to a list as much of `text` as fits. */
static void append(char *list, size_t size, const char *text) {
  size_t used = strlen(list), length = strlen(text);
  if (used && used + 2 < size) {
    memcpy(list + used, ", ", 2);
    used += 2;
  }
  length = length < size - used - 1 ? length : size - used - 1;
  memcpy(list + used, text, length);
  list[used + length] = 0;
}

static int choose_device(GpuDevice *d, const char *name) {
  uint32_t count = 0;
  if (!check(d, d->vkEnumeratePhysicalDevices(d->instance, &count, NULL),
             "list the GPUs")) {
    return 0;
  }
  VkPhysicalDevice *devices = calloc(count ? count : 1, sizeof *devices);
  if (!devices) {
    gpu_fail(d, "this computer has no memory left");
    return 0;
  }
  VkResult listed = d->vkEnumeratePhysicalDevices(d->instance, &count, devices);
  if (listed != VK_INCOMPLETE && !check(d, listed, "list the GPUs")) {
    free(devices);
    return 0;
  }
  char found[300] = "", unusable[400] = "";
  int best = -1, software = 0;
  for (uint32_t i = 0; i < count; i++) {
    Candidate c = {.physical = devices[i]};
    VkPhysicalDeviceProperties properties;
    d->vkGetPhysicalDeviceProperties(devices[i], &properties);
    snprintf(c.info.name, sizeof c.info.name, "%.255s", properties.deviceName);
    append(found, sizeof found, c.info.name);
    int score = rank(properties.deviceType);
    c.info.software = !score;
    if (name ? !contains(c.info.name, name) : c.info.software) {
      software |= !name;
      continue;
    }
    const char *reason = inspect(d, &c, properties.apiVersion);
    if (reason) {
      char text[400];
      snprintf(text, sizeof text, "%.200s cannot compile because %s", c.info.name,
               reason);
      append(unusable, sizeof unusable, text);
    } else if (score > best) {
      best = score;
      d->physical = c.physical;
      d->info = c.info;
      d->family = c.family;
      d->clock_bits = c.clock_bits;
      d->clock_period = c.clock_period;
      d->subgroup_required = c.subgroup_required;
    }
  }
  free(devices);
  if (best >= 0) {
    return 1;
  }
  if (*unusable) {
    gpu_fail(d, "%s", unusable);
  } else if (name) {
    gpu_fail(d, "no GPU is named \"%.80s\"; Vulkan offers %s", name,
             *found ? found : "none");
  } else if (software) {
    gpu_fail(d, "no GPU found; Vulkan offers only %s, which runs on the processor",
             found);
  } else {
    gpu_fail(d, "no GPU found");
  }
  return 0;
}

static int start_device(GpuDevice *d) {
  float priority = 1;
  VkDeviceQueueCreateInfo queue = {.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
                                   .queueFamilyIndex = d->family,
                                   .queueCount = 1,
                                   .pQueuePriorities = &priority};
  VkPhysicalDeviceVulkan13Features features = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES,
      .subgroupSizeControl = 1,
      .computeFullSubgroups = 1,
      .synchronization2 = 1};
  VkDeviceCreateInfo create = {.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
                               .pNext = &features,
                               .queueCreateInfoCount = 1,
                               .pQueueCreateInfos = &queue};
  if (!check(d, d->vkCreateDevice(d->physical, &create, NULL, &d->device),
             "open the GPU")) {
    d->device = NULL;
    return 0;
  }
#define LOAD(result, name, parameters)                                                 \
  d->name = (result(*) parameters)d->vkGetDeviceProcAddr(d->device, #name);            \
  if (!d->name) {                                                                      \
    gpu_fail(d, "the GPU's driver has no " #name);                                     \
    return 0;                                                                          \
  }
  VULKAN_DEVICE_FUNCTIONS(LOAD)
#undef LOAD
  d->vkGetPhysicalDeviceMemoryProperties(d->physical, &d->memory);
  d->vkGetDeviceQueue(d->device, d->family, 0, &d->queue);
  VkCommandPoolCreateInfo pool = {.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
                                  .queueFamilyIndex = d->family};
  if (!check(d, d->vkCreateCommandPool(d->device, &pool, NULL, &d->commands),
             "prepare the GPU's commands")) {
    return 0;
  }
  VkCommandBufferAllocateInfo allocate = {
      .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
      .commandPool = d->commands,
      .commandBufferCount = 1};
  VkFenceCreateInfo fence = {.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
  return check(d, d->vkAllocateCommandBuffers(d->device, &allocate, &d->command),
               "prepare the GPU's commands") &&
         check(d, d->vkCreateFence(d->device, &fence, NULL, &d->fence),
               "prepare the GPU's commands");
}

GpuDevice *gpu_open(const char *name, char reason[GPU_REASON]) {
  uint64_t start = now();
  *reason = 0;
  GpuDevice *d = calloc(1, sizeof *d);
  if (!d) {
    snprintf(reason, GPU_REASON, "this computer has no memory left");
    return NULL;
  }
  if (!name) {
    name = getenv("ZIRAN_GPU");
  }
  if (name && !*name) {
    name = NULL;
  }
  d->up.avoided = VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
  d->down.preferred = VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
  d->stage = "other";
  if (!load_library(d) || !choose_device(d, name) || !start_device(d)) {
    snprintf(reason, GPU_REASON, "%s", d->error);
    gpu_close(d);
    return NULL;
  }
  add_host_time(d, "open", start, 1);
  return d;
}

/* Returns the memory type that has `required`, most of `preferred` and least of
 * `avoided`. */
static uint32_t memory_type(GpuDevice *d, uint32_t allowed, uint32_t required,
                            uint32_t preferred, uint32_t avoided) {
  uint32_t best = UINT32_MAX;
  int best_score = 0;
  for (uint32_t i = 0; i < d->memory.memoryTypeCount; i++) {
    uint32_t flags = d->memory.memoryTypes[i].propertyFlags;
    if (!(allowed >> i & 1) || (flags & required) != required) {
      continue;
    }
    int score = 4 + ((flags & preferred) == preferred) * 2 - !!(flags & avoided);
    if (score > best_score) {
      best_score = score;
      best = i;
    }
  }
  return best;
}

static void unlink_buffer(GpuBuffer *b) {
  if (b->link) {
    *b->link = b->next;
    if (b->next) {
      b->next->link = b->link;
    }
  }
}

static void destroy_buffer(GpuDevice *d, GpuBuffer *b) {
  unlink_buffer(b);
  if (b->buffer) {
    d->vkDestroyBuffer(d->device, b->buffer, NULL);
  }
  if (b->memory) {
    d->vkFreeMemory(d->device, b->memory, NULL);
  }
  free(b);
}

static GpuBuffer *create_buffer(GpuDevice *d, size_t bytes, uint32_t usage,
                                uint32_t required, uint32_t preferred,
                                uint32_t avoided) {
  GpuBuffer *b = calloc(1, sizeof *b);
  if (!b) {
    gpu_fail(d, "this computer has no memory left");
    return NULL;
  }
  b->bytes = bytes;
  VkBufferCreateInfo create = {
      .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = bytes, .usage = usage};
  VkMemoryRequirements needs;
  if (!check(d, d->vkCreateBuffer(d->device, &create, NULL, &b->buffer),
             "create a GPU buffer")) {
    b->buffer = 0;
    destroy_buffer(d, b);
    return NULL;
  }
  d->vkGetBufferMemoryRequirements(d->device, b->buffer, &needs);
  VkMemoryAllocateInfo allocate = {
      .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
      .allocationSize = needs.size,
      .memoryTypeIndex =
          memory_type(d, needs.memoryTypeBits, required, preferred, avoided)};
  if (allocate.memoryTypeIndex == UINT32_MAX) {
    gpu_fail(d, "the GPU has no memory of a needed kind");
    destroy_buffer(d, b);
    return NULL;
  }
  if (!check(d, d->vkAllocateMemory(d->device, &allocate, NULL, &b->memory),
             "allocate GPU memory")) {
    b->memory = 0;
    destroy_buffer(d, b);
    return NULL;
  }
  void *mapped = NULL;
  if (!check(d, d->vkBindBufferMemory(d->device, b->buffer, b->memory, 0),
             "allocate GPU memory") ||
      ((required & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) &&
       !check(d, d->vkMapMemory(d->device, b->memory, 0, VK_WHOLE_SIZE, 0, &mapped),
              "reach GPU memory"))) {
    destroy_buffer(d, b);
    return NULL;
  }
  b->mapped = mapped;
  return b;
}

static void link_buffer(GpuBuffer **list, GpuBuffer *b) {
  b->next = *list;
  b->link = list;
  if (b->next) {
    b->next->link = &b->next;
  }
  *list = b;
}

GpuBuffer *gpu_buffer(GpuDevice *d, size_t bytes) {
  if (d->failed) {
    return NULL;
  }
  bytes = bytes < 4 ? 4 : bytes;
  if (bytes % 4 || bytes > d->info.buffer_bytes) {
    gpu_fail(
        d, "a buffer of %zu bytes does not fit; %s takes multiples of four up to %llu",
        bytes, d->info.name, (unsigned long long)d->info.buffer_bytes);
    return NULL;
  }
  GpuBuffer *b = create_buffer(
      d, bytes,
      VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT |
          VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
      0, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT);
  if (b) {
    link_buffer(&d->buffers, b);
  }
  return b;
}

GpuBuffer *gpu_upload_buffer(GpuDevice *d, size_t bytes, unsigned char **mapped) {
  *mapped = NULL;
  if (d->failed) {
    return NULL;
  }
  GpuBuffer *b = create_buffer(
      d, bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
      d->up.preferred, d->up.avoided | VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
  if (b) {
    link_buffer(&d->buffers, b);
    *mapped = b->mapped;
  }
  return b;
}

size_t gpu_buffer_bytes(const GpuBuffer *b) {
  return b ? b->bytes : 0;
}

void gpu_release(GpuDevice *d, GpuBuffer *b) {
  if (!b || d->hung) {
    return;
  }
  if (d->recording) {
    unlink_buffer(b);
    link_buffer(&d->released, b);
  } else {
    destroy_buffer(d, b);
  }
}

static VkDescriptorSetLayout set_layout(GpuDevice *d, uint32_t count) {
  if (!d->layouts[count]) {
    VkDescriptorSetLayoutBinding bindings[GPU_BUFFERS];
    for (uint32_t i = 0; i < count; i++) {
      bindings[i] = (VkDescriptorSetLayoutBinding){
          .binding = i,
          .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
          .descriptorCount = 1,
          .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT};
    }
    VkDescriptorSetLayoutCreateInfo create = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount = count,
        .pBindings = bindings};
    if (!check(d,
               d->vkCreateDescriptorSetLayout(d->device, &create, NULL,
                                              &d->layouts[count]),
               "prepare a shader")) {
      d->layouts[count] = 0;
    }
  }
  return d->layouts[count];
}

#include "pipeline_cache.h"

static void create_pipeline(GpuDevice *d, GpuProgram *p, const uint32_t *constants,
                            uint32_t count) {
  const GpuShader *shader = p->shader;
  VkDescriptorSetLayout sets = set_layout(d, shader->buffers);
  VkPushConstantRange push = {.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT,
                              .size = shader->push_bytes};
  VkPipelineLayoutCreateInfo layout = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
      .setLayoutCount = 1,
      .pSetLayouts = &sets,
      .pushConstantRangeCount = shader->push_bytes != 0,
      .pPushConstantRanges = &push};
  if (d->failed ||
      !check(d, d->vkCreatePipelineLayout(d->device, &layout, NULL, &p->layout),
             "prepare a shader")) {
    p->layout = 0;
    return;
  }
  VkShaderModule module;
  VkShaderModuleCreateInfo code = {.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
                                   .codeSize =
                                       shader->word_count * sizeof *shader->words,
                                   .pCode = shader->words};
  if (!check(d, d->vkCreateShaderModule(d->device, &code, NULL, &module),
             "prepare a shader")) {
    return;
  }
  VkSpecializationMapEntry entries[GPU_CONSTANTS];
  for (uint32_t i = 0; i < count; i++) {
    entries[i] = (VkSpecializationMapEntry){
        .constantID = i, .offset = i * 4, .size = sizeof *constants};
  }
  VkSpecializationInfo special = {.mapEntryCount = count,
                                  .pMapEntries = entries,
                                  .dataSize = count * sizeof *constants,
                                  .pData = constants};
  VkPipelineShaderStageRequiredSubgroupSizeCreateInfo size = {
      .sType =
          VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_REQUIRED_SUBGROUP_SIZE_CREATE_INFO,
      .requiredSubgroupSize = d->subgroup_required};
  VkComputePipelineCreateInfo create = {
      .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
      .stage = {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                .pNext = shader->subgroups && d->subgroup_required ? &size : NULL,
                .flags =
                    shader->subgroups
                        ? VK_PIPELINE_SHADER_STAGE_CREATE_REQUIRE_FULL_SUBGROUPS_BIT
                        : 0,
                .stage = VK_SHADER_STAGE_COMPUTE_BIT,
                .module = module,
                .pName = "main",
                .pSpecializationInfo = count ? &special : NULL},
      .layout = p->layout,
      .basePipelineIndex = -1};
  PipelineFile file = {0};
  VkPipelineCache cache = pipeline_open(d, &file, shader, constants, count);
  if (!cache || !check(d,
                       d->vkCreateComputePipelines(d->device, cache, 1, &create, NULL,
                                                   &p->pipeline),
                       "prepare a shader")) {
    p->pipeline = 0;
  }
  if (cache) {
    pipeline_close(d, &file, cache);
  }
  d->vkDestroyShaderModule(d->device, module, NULL);
}

GpuProgram *gpu_program(GpuDevice *d, const GpuShader *shader,
                        const uint32_t *constants, uint32_t count) {
  if (d->failed) {
    return NULL;
  }
  if (shader->buffers > GPU_BUFFERS || shader->push_bytes > GPU_PUSH_BYTES ||
      count > GPU_CONSTANTS) {
    gpu_fail(d, "shader %s asks for more buffers or constants than a program has",
             shader->name);
    return NULL;
  }
  uint64_t start = now();
  GpuProgram *p = calloc(1, sizeof *p);
  if (!p) {
    gpu_fail(d, "this computer has no memory left");
    return NULL;
  }
  p->shader = shader;
  p->next = d->programs;
  d->programs = p;
  create_pipeline(d, p, constants, count);
  add_host_time(d, "programs", start, 1);
  return d->failed ? NULL : p;
}

static int append_handle(GpuDevice *d, Handles *list, uint64_t handle) {
  if (!grow(d, &list->items, list->count, &list->capacity, sizeof *list->items)) {
    return 0;
  }
  list->items[list->count++] = handle;
  return 1;
}

/* Reads the GPU's clock once the steps so far are done. The time until the next reading
 * belongs to `stage`. */
static void mark(GpuDevice *d, size_t stage) {
  if (!d->clock_bits ||
      !grow(d, &d->marks, d->mark_count, &d->mark_capacity, sizeof *d->marks)) {
    return;
  }
  size_t pool = d->mark_count / QUERIES;
  uint32_t query = (uint32_t)(d->mark_count % QUERIES);
  if (pool == d->clocks.count) {
    VkQueryPoolCreateInfo create = {.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO,
                                    .queryType = VK_QUERY_TYPE_TIMESTAMP,
                                    .queryCount = QUERIES};
    VkQueryPool created;
    if (!check(d, d->vkCreateQueryPool(d->device, &create, NULL, &created),
               "prepare the GPU's clock")) {
      return;
    }
    if (!append_handle(d, &d->clocks, created)) {
      d->vkDestroyQueryPool(d->device, created, NULL);
      return;
    }
  }
  if (!query) {
    d->vkCmdResetQueryPool(d->command, d->clocks.items[pool], 0, QUERIES);
  }
  d->vkCmdWriteTimestamp2(d->command, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                          d->clocks.items[pool], query);
  d->marks[d->mark_count++] = stage;
}

static void barrier(GpuDevice *d, uint64_t to_stage, uint64_t to_access) {
  VkMemoryBarrier2 memory = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,
                             .srcStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT |
                                             VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,
                             .srcAccessMask = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT |
                                              VK_ACCESS_2_TRANSFER_WRITE_BIT,
                             .dstStageMask = to_stage,
                             .dstAccessMask = to_access};
  VkDependencyInfo dependency = {.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
                                 .memoryBarrierCount = 1,
                                 .pMemoryBarriers = &memory};
  d->vkCmdPipelineBarrier2(d->command, &dependency);
}

/* Opens the command buffer if needed, and orders the next step after earlier ones. The
 * barrier's first scope reaches back through earlier submissions of this queue too. */
static int step(GpuDevice *d, const char *name) {
  if (d->failed) {
    return 0;
  }
  if (!d->recording) {
    VkCommandBufferBeginInfo begin = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
        .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
    if (!check(d, d->vkResetCommandPool(d->device, d->commands, 0), "record work") ||
        !check(d, d->vkBeginCommandBuffer(d->command, &begin), "record work")) {
      return 0;
    }
    d->recording = 1;
    d->mark_count = 0;
  }
  size_t stage = timing(d, name);
  if (d->failed) {
    return 0;
  }
  if (!d->mark_count || d->marks[d->mark_count - 1] != stage) {
    mark(d, stage);
  }
  d->timings[stage].runs++;
  if (!d->together || !d->group_started) {
    barrier(d,
            VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT |
                VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT |
                VK_PIPELINE_STAGE_2_DRAW_INDIRECT_BIT,
            VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT |
                VK_ACCESS_2_TRANSFER_READ_BIT | VK_ACCESS_2_TRANSFER_WRITE_BIT |
                VK_ACCESS_2_INDIRECT_COMMAND_READ_BIT);
    d->group_started = 1;
  }
  return !d->failed;
}

void gpu_stage(GpuDevice *d, const char *name) {
  d->stage = name;
}

void gpu_together(GpuDevice *d, int on) {
  d->together = on;
  d->group_started = 0;
}

/* Returns a block with `bytes` free at `offset`. */
static GpuBuffer *staging(GpuDevice *d, Staging *s, size_t bytes, size_t *offset) {
  while (s->current < s->count &&
         s->blocks[s->current]->bytes - s->used[s->current] < bytes) {
    s->current++;
  }
  if (s->current == s->count) {
    size_t capacity = s->capacity;
    if (!grow(d, &s->blocks, s->count, &capacity, sizeof *s->blocks) ||
        !grow(d, &s->used, s->count, &s->capacity, sizeof *s->used)) {
      return NULL;
    }
    size_t size = s->count ? s->blocks[s->count - 1]->bytes * 2 : (size_t)1 << 20;
    size = size > (size_t)64 << 20 ? (size_t)64 << 20 : size;
    size = size < bytes ? bytes : size;
    GpuBuffer *b = create_buffer(
        d, size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
        s->preferred, s->avoided | VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (!b) {
      return NULL;
    }
    s->blocks[s->count] = b;
    s->used[s->count++] = 0;
  }
  *offset = s->used[s->current];
  s->used[s->current] += (bytes + 15) & ~(size_t)15;
  if (s->used[s->current] > s->blocks[s->current]->bytes) {
    s->used[s->current] = s->blocks[s->current]->bytes;
  }
  return s->blocks[s->current];
}

static int in_range(GpuDevice *d, const GpuBuffer *b, size_t offset, size_t bytes,
                    const char *action) {
  if (d->failed) {
    return 0;
  }
  if (!b || offset % 4 || bytes % 4 || offset > b->bytes || bytes > b->bytes - offset) {
    gpu_fail(d, "stage %s cannot %s %zu bytes at %zu of a buffer of %zu", d->stage,
             action, bytes, offset, gpu_buffer_bytes(b));
    return 0;
  }
  return 1;
}

static void copy(GpuDevice *d, VkBuffer from, size_t from_offset, VkBuffer to,
                 size_t to_offset, size_t bytes) {
  VkBufferCopy region = {from_offset, to_offset, bytes};
  d->vkCmdCopyBuffer(d->command, from, to, 1, &region);
}

void gpu_write(GpuDevice *d, GpuBuffer *b, size_t offset, const void *data,
               size_t bytes) {
  if (!in_range(d, b, offset, bytes, "write") || !bytes) {
    return;
  }
  uint64_t start = now();
  size_t at;
  GpuBuffer *from = staging(d, &d->up, bytes, &at);
  if (!from) {
    return;
  }
  memcpy(from->mapped + at, data, bytes);
  add_host_time(d, "copy in", start, 0);
  if (step(d, "copy in")) {
    copy(d, from->buffer, at, b->buffer, offset, bytes);
  }
}

void gpu_read(GpuDevice *d, GpuBuffer *b, size_t offset, void *data, size_t bytes) {
  if (!in_range(d, b, offset, bytes, "read") || !bytes) {
    return;
  }
  size_t at;
  GpuBuffer *to = staging(d, &d->down, bytes, &at);
  if (!to ||
      !grow(d, &d->readings, d->reading_count, &d->reading_capacity,
            sizeof *d->readings) ||
      !step(d, "copy out")) {
    return;
  }
  copy(d, b->buffer, offset, to->buffer, at, bytes);
  d->readings[d->reading_count++] = (Reading){data, to->mapped + at, bytes};
}

void gpu_fill(GpuDevice *d, GpuBuffer *b, size_t offset, size_t bytes, uint32_t word) {
  if (in_range(d, b, offset, bytes, "fill") && bytes && step(d, d->stage)) {
    d->vkCmdFillBuffer(d->command, b->buffer, offset, bytes, word);
  }
}

void gpu_copy(GpuDevice *d, GpuBuffer *from, size_t from_offset, GpuBuffer *to,
              size_t to_offset, size_t bytes) {
  if (!in_range(d, from, from_offset, bytes, "copy") ||
      !in_range(d, to, to_offset, bytes, "copy") || !bytes) {
    return;
  }
  if (from == to && from_offset < to_offset + bytes &&
      to_offset < from_offset + bytes) {
    gpu_fail(d, "stage %s copies overlapping parts of one buffer", d->stage);
    return;
  }
  if (step(d, d->stage)) {
    copy(d, from->buffer, from_offset, to->buffer, to_offset, bytes);
  }
}

/* Records everything of a dispatch but the dispatch itself. */
static int prepare(GpuDevice *d, GpuProgram *p, GpuBuffer *const *buffers,
                   uint32_t count, const void *push, size_t push_bytes) {
  if (d->failed) {
    return 0;
  }
  if (!p || count != p->shader->buffers || push_bytes != p->shader->push_bytes) {
    gpu_fail(d,
             "shader %s takes %u buffers and %u bytes, and stage %s gives %u and %zu",
             p ? p->shader->name : "(none)", p ? p->shader->buffers : 0,
             p ? p->shader->push_bytes : 0, d->stage, count, push_bytes);
    return 0;
  }
  VkDescriptorBufferInfo infos[GPU_BUFFERS];
  VkWriteDescriptorSet writes[GPU_BUFFERS];
  if (!step(d, d->stage)) {
    return 0;
  }
  if (count) {
    size_t pool = d->set_count / SETS;
    if (pool == d->sets.count) {
      VkDescriptorPoolSize size = {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                                   SETS * GPU_BUFFERS};
      VkDescriptorPoolCreateInfo create = {
          .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
          .maxSets = SETS,
          .poolSizeCount = 1,
          .pPoolSizes = &size};
      VkDescriptorPool created;
      if (!check(d, d->vkCreateDescriptorPool(d->device, &create, NULL, &created),
                 "record work")) {
        return 0;
      }
      if (!append_handle(d, &d->sets, created)) {
        d->vkDestroyDescriptorPool(d->device, created, NULL);
        return 0;
      }
    }
    VkDescriptorSet set;
    VkDescriptorSetAllocateInfo allocate = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
        .descriptorPool = d->sets.items[pool],
        .descriptorSetCount = 1,
        .pSetLayouts = &d->layouts[count]};
    if (!check(d, d->vkAllocateDescriptorSets(d->device, &allocate, &set),
               "record work")) {
      return 0;
    }
    d->set_count++;
    for (uint32_t i = 0; i < count; i++) {
      if (!buffers[i]) {
        gpu_fail(d, "stage %s gives shader %s no buffer %u", d->stage, p->shader->name,
                 i);
        return 0;
      }
      infos[i] = (VkDescriptorBufferInfo){buffers[i]->buffer, 0, VK_WHOLE_SIZE};
      writes[i] =
          (VkWriteDescriptorSet){.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                                 .dstSet = set,
                                 .dstBinding = i,
                                 .descriptorCount = 1,
                                 .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                                 .pBufferInfo = &infos[i]};
    }
    d->vkUpdateDescriptorSets(d->device, count, writes, 0, NULL);
    d->vkCmdBindDescriptorSets(d->command, VK_PIPELINE_BIND_POINT_COMPUTE, p->layout, 0,
                               1, &set, 0, NULL);
  }
  d->vkCmdBindPipeline(d->command, VK_PIPELINE_BIND_POINT_COMPUTE, p->pipeline);
  if (push_bytes) {
    d->vkCmdPushConstants(d->command, p->layout, VK_SHADER_STAGE_COMPUTE_BIT, 0,
                          (uint32_t)push_bytes, push);
  }
  return 1;
}

void gpu_dispatch(GpuDevice *d, GpuProgram *p, GpuBuffer *const *buffers,
                  uint32_t count, const void *push, size_t push_bytes,
                  uint32_t groups) {
  if (!d->failed && groups > d->info.group_count) {
    gpu_fail(d, "stage %s runs %u workgroups at once and %s takes %u", d->stage, groups,
             d->info.name, d->info.group_count);
  }
  if (prepare(d, p, buffers, count, push, push_bytes)) {
    d->vkCmdDispatch(d->command, groups, 1, 1);
  }
}

void gpu_dispatch_indirect(GpuDevice *d, GpuProgram *p, GpuBuffer *const *buffers,
                           uint32_t count, const void *push, size_t push_bytes,
                           GpuBuffer *groups, size_t offset) {
  if (in_range(d, groups, offset, 12, "take the size of a dispatch from") &&
      prepare(d, p, buffers, count, push, push_bytes)) {
    d->vkCmdDispatchIndirect(d->command, groups->buffer, offset);
  }
}

/* Adds the time between neighboring marks to the stage of the first. */
static void collect_clock(GpuDevice *d) {
  uint64_t times[QUERIES], last = 0;
  uint64_t mask = d->clock_bits < 64 ? (UINT64_C(1) << d->clock_bits) - 1 : UINT64_MAX;
  for (size_t i = 0; i < d->mark_count; i++) {
    if (i % QUERIES == 0) {
      size_t left = d->mark_count - i;
      uint32_t count = (uint32_t)(left < QUERIES ? left : QUERIES);
      if (!check(d,
                 d->vkGetQueryPoolResults(d->device, d->clocks.items[i / QUERIES], 0,
                                          count, sizeof times, times, sizeof *times,
                                          VK_QUERY_RESULT_64_BIT |
                                              VK_QUERY_RESULT_WAIT_BIT),
                 "read the GPU's clock")) {
        return;
      }
    }
    uint64_t time = times[i % QUERIES] & mask;
    if (i) {
      d->timings[d->marks[i - 1]].gpu_ns +=
          (uint64_t)((double)((time - last) & mask) * d->clock_period);
    }
    last = time;
  }
}

/* Forgets the recorded work, which has run or never will. */
static void reset(GpuDevice *d) {
  d->recording = d->group_started = 0;
  d->reading_count = d->mark_count = d->set_count = 0;
  while (d->released) {
    destroy_buffer(d, d->released);
  }
  Staging *both[] = {&d->up, &d->down};
  for (int i = 0; i < 2; i++) {
    both[i]->current = 0;
    for (size_t j = 0; j < both[i]->count; j++) {
      both[i]->used[j] = 0;
    }
  }
}

int gpu_submit(GpuDevice *d) {
  return gpu_submit_with(d, NULL, NULL);
}

int gpu_submit_with(GpuDevice *d, void (*prepare)(void *), void *context) {
  if (d->failed || !d->recording) {
    if (!d->hung) {
      reset(d);
    }
    return !d->failed;
  }
  if (d->reading_count) {
    /* Waiting for a fence alone does not make the GPU's writes visible here. */
    barrier(d, VK_PIPELINE_STAGE_2_HOST_BIT, VK_ACCESS_2_HOST_READ_BIT);
  }
  /* The last mark only ends the time of the one before it. */
  mark(d, 0);
  if (d->failed || !check(d, d->vkEndCommandBuffer(d->command), "record work")) {
    reset(d);
    return 0;
  }
  uint64_t start = now();
  VkCommandBufferSubmitInfo command = {.sType =
                                           VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO,
                                       .commandBuffer = d->command};
  VkSubmitInfo2 submit = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2,
                          .commandBufferInfoCount = 1,
                          .pCommandBufferInfos = &command};
  if (check(d, d->vkQueueSubmit2(d->queue, 1, &submit, d->fence), "start the GPU")) {
    if (prepare) {
      add_host_time(d, "wait", start, 0);
      start = now();
      prepare(context);
      add_host_time(d, "prepare next upload", start, 1);
      start = now();
    }
    VkResult waited = d->vkWaitForFences(d->device, 1, &d->fence, 1,
                                         WAIT_SECONDS * UINT64_C(1000000000));
    if (waited == VK_TIMEOUT) {
      d->hung = 1;
      gpu_fail(d, "the GPU did not finish within %d seconds", WAIT_SECONDS);
      return 0;
    }
    if (check(d, waited, "wait for the GPU")) {
      check(d, d->vkResetFences(d->device, 1, &d->fence), "wait for the GPU");
    }
  }
  add_host_time(d, "wait", start, 1);
  if (!d->failed) {
    start = now();
    for (size_t i = 0; i < d->reading_count; i++) {
      memcpy(d->readings[i].data, d->readings[i].from, d->readings[i].bytes);
    }
    if (d->reading_count) {
      add_host_time(d, "copy out", start, 0);
    }
    collect_clock(d);
  }
  for (size_t i = 0; i < d->sets.count && i * SETS < d->set_count; i++) {
    d->vkResetDescriptorPool(d->device, d->sets.items[i], 0);
  }
  reset(d);
  return !d->failed;
}

static void free_staging(GpuDevice *d, Staging *s) {
  for (size_t i = 0; i < s->count; i++) {
    destroy_buffer(d, s->blocks[i]);
  }
  free(s->blocks);
  free(s->used);
}

void gpu_close(GpuDevice *d) {
  if (!d) {
    return;
  }
  /* Work that never ended may still use its memory. The process ends soon anyway. */
  if (d->hung) {
    return;
  }
  if (d->device) {
    if (d->vkDeviceWaitIdle) {
      d->vkDeviceWaitIdle(d->device);
    }
    while (d->buffers) {
      destroy_buffer(d, d->buffers);
    }
    while (d->released) {
      destroy_buffer(d, d->released);
    }
    free_staging(d, &d->up);
    free_staging(d, &d->down);
    while (d->programs) {
      GpuProgram *p = d->programs;
      d->programs = p->next;
      if (p->pipeline) {
        d->vkDestroyPipeline(d->device, p->pipeline, NULL);
      }
      if (p->layout) {
        d->vkDestroyPipelineLayout(d->device, p->layout, NULL);
      }
      free(p);
    }
    for (size_t i = 0; i <= GPU_BUFFERS; i++) {
      if (d->layouts[i]) {
        d->vkDestroyDescriptorSetLayout(d->device, d->layouts[i], NULL);
      }
    }
    for (size_t i = 0; i < d->sets.count; i++) {
      d->vkDestroyDescriptorPool(d->device, d->sets.items[i], NULL);
    }
    for (size_t i = 0; i < d->clocks.count; i++) {
      d->vkDestroyQueryPool(d->device, d->clocks.items[i], NULL);
    }
    if (d->fence) {
      d->vkDestroyFence(d->device, d->fence, NULL);
    }
    if (d->commands) {
      d->vkDestroyCommandPool(d->device, d->commands, NULL);
    }
    if (d->vkDestroyDevice) {
      d->vkDestroyDevice(d->device, NULL);
    }
  }
  if (d->instance && d->vkDestroyInstance) {
    d->vkDestroyInstance(d->instance, NULL);
  }
  free(d->readings);
  free(d->sets.items);
  free(d->clocks.items);
  free(d->marks);
  free(d->timings);
  free(d);
}

#endif
