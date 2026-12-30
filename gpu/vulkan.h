#ifndef ZIRAN_GPU_VULKAN_H
#define ZIRAN_GPU_VULKAN_H
#include <stddef.h>
#include <stdint.h>

/* The part of the Vulkan 1.3 interface that device.c uses, written from the
 * specification (https://docs.vulkan.org/spec/latest/), so that building Ziran needs no
 * Vulkan headers. Names and layouts are Vulkan's. Fields nobody reads are grouped under
 * names with an underscore. tests/test_gpu_device.py compares every size, offset and
 * number below with <vulkan/vulkan_core.h> where that is installed. */

typedef struct VkInstance_T *VkInstance;
typedef struct VkPhysicalDevice_T *VkPhysicalDevice;
typedef struct VkDevice_T *VkDevice;
typedef struct VkQueue_T *VkQueue;
typedef struct VkCommandBuffer_T *VkCommandBuffer;
/* The other handles are 64-bit numbers on every platform. */
typedef uint64_t VkBuffer, VkDeviceMemory, VkFence, VkQueryPool, VkShaderModule,
    VkPipelineCache, VkPipelineLayout, VkPipeline, VkDescriptorSetLayout,
    VkDescriptorPool, VkDescriptorSet, VkCommandPool;
typedef int32_t VkResult;
typedef void (*VkFunction)(void);

#define VK_WHOLE_SIZE (~(uint64_t)0)
#define VK_VERSION_1_3 (UINT32_C(1) << 22 | UINT32_C(3) << 12)

enum {
  VK_SUCCESS = 0,
  VK_TIMEOUT = 2,
  VK_INCOMPLETE = 5,
  VK_ERROR_OUT_OF_HOST_MEMORY = -1,
  VK_ERROR_OUT_OF_DEVICE_MEMORY = -2,
  VK_ERROR_INITIALIZATION_FAILED = -3,
  VK_ERROR_DEVICE_LOST = -4,
  VK_ERROR_FEATURE_NOT_PRESENT = -8,
  VK_ERROR_INCOMPATIBLE_DRIVER = -9
};

enum {
  VK_STRUCTURE_TYPE_APPLICATION_INFO = 0,
  VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO = 1,
  VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO = 2,
  VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO = 3,
  VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO = 5,
  VK_STRUCTURE_TYPE_FENCE_CREATE_INFO = 8,
  VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO = 11,
  VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO = 12,
  VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO = 16,
  VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO = 17,
  VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO = 18,
  VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO = 29,
  VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO = 30,
  VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO = 32,
  VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO = 33,
  VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO = 34,
  VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET = 35,
  VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO = 39,
  VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO = 40,
  VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO = 42,
  VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES = 53,
  VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_PROPERTIES = 54,
  VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2 = 1000059001,
  VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_PROPERTIES = 1000094000,
  VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES = 1000196000,
  VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_REQUIRED_SUBGROUP_SIZE_CREATE_INFO =
      1000225001,
  VK_STRUCTURE_TYPE_MEMORY_BARRIER_2 = 1000314000,
  VK_STRUCTURE_TYPE_DEPENDENCY_INFO = 1000314003,
  VK_STRUCTURE_TYPE_SUBMIT_INFO_2 = 1000314004,
  VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO = 1000314006
};

enum {
  VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU = 1,
  VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU = 2,
  VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU = 3,
  VK_PHYSICAL_DEVICE_TYPE_CPU = 4,
  VK_QUEUE_GRAPHICS_BIT = 1,
  VK_QUEUE_COMPUTE_BIT = 2,
  VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT = 1,
  VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT = 2,
  VK_MEMORY_PROPERTY_HOST_COHERENT_BIT = 4,
  VK_MEMORY_PROPERTY_HOST_CACHED_BIT = 8,
  VK_MEMORY_HEAP_DEVICE_LOCAL_BIT = 1,
  VK_BUFFER_USAGE_TRANSFER_SRC_BIT = 0x1,
  VK_BUFFER_USAGE_TRANSFER_DST_BIT = 0x2,
  VK_BUFFER_USAGE_STORAGE_BUFFER_BIT = 0x20,
  VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT = 0x100,
  VK_SHADER_STAGE_COMPUTE_BIT = 0x20,
  VK_PIPELINE_SHADER_STAGE_CREATE_REQUIRE_FULL_SUBGROUPS_BIT = 2,
  VK_PIPELINE_BIND_POINT_COMPUTE = 1,
  VK_DESCRIPTOR_TYPE_STORAGE_BUFFER = 7,
  VK_QUERY_TYPE_TIMESTAMP = 2,
  VK_QUERY_RESULT_64_BIT = 1,
  VK_QUERY_RESULT_WAIT_BIT = 2,
  VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT = 1,
  VK_SUBGROUP_FEATURE_BASIC_BIT = 1,
  VK_SUBGROUP_FEATURE_ARITHMETIC_BIT = 4,
  VK_SUBGROUP_FEATURE_BALLOT_BIT = 8,
  VK_SUBGROUP_FEATURE_SHUFFLE_BIT = 0x10
};

#define VK_PIPELINE_STAGE_2_DRAW_INDIRECT_BIT UINT64_C(0x2)
#define VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT UINT64_C(0x800)
#define VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT UINT64_C(0x1000)
#define VK_PIPELINE_STAGE_2_HOST_BIT UINT64_C(0x4000)
#define VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT UINT64_C(0x10000)
#define VK_ACCESS_2_INDIRECT_COMMAND_READ_BIT UINT64_C(0x1)
#define VK_ACCESS_2_TRANSFER_READ_BIT UINT64_C(0x800)
#define VK_ACCESS_2_TRANSFER_WRITE_BIT UINT64_C(0x1000)
#define VK_ACCESS_2_HOST_READ_BIT UINT64_C(0x2000)
#define VK_ACCESS_2_SHADER_STORAGE_READ_BIT UINT64_C(0x200000000)
#define VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT UINT64_C(0x400000000)

typedef struct {
  int32_t sType;
  const void *pNext;
  const char *pApplicationName;
  uint32_t applicationVersion;
  const char *pEngineName;
  uint32_t engineVersion, apiVersion;
} VkApplicationInfo;

typedef struct {
  int32_t sType;
  const void *pNext;
  uint32_t flags;
  const VkApplicationInfo *pApplicationInfo;
  uint32_t enabledLayerCount;
  const char *const *ppEnabledLayerNames;
  uint32_t enabledExtensionCount;
  const char *const *ppEnabledExtensionNames;
} VkInstanceCreateInfo;

typedef struct {
  uint32_t before_storage[7];
  uint32_t maxStorageBufferRange, maxPushConstantsSize;
  uint32_t before_stage_buffers[10];
  uint32_t maxPerStageDescriptorStorageBuffers;
  uint32_t before_compute[34];
  uint32_t maxComputeSharedMemorySize, maxComputeWorkGroupCount[3];
  uint32_t maxComputeWorkGroupInvocations, maxComputeWorkGroupSize[3];
  uint32_t before_period[44];
  float timestampPeriod;
  uint32_t after_period[13];
  uint64_t copy_alignments[3];
} VkPhysicalDeviceLimits;

typedef struct {
  uint32_t apiVersion, driverVersion, vendorID, deviceID;
  int32_t deviceType;
  char deviceName[256];
  uint8_t pipelineCacheUUID[16];
  VkPhysicalDeviceLimits limits;
  uint32_t sparse_properties[5];
} VkPhysicalDeviceProperties;

typedef struct {
  int32_t sType;
  void *pNext;
  VkPhysicalDeviceProperties properties;
} VkPhysicalDeviceProperties2;

typedef struct {
  int32_t sType;
  void *pNext;
  uint32_t subgroupSize, supportedStages, supportedOperations, quad_operations;
} VkPhysicalDeviceSubgroupProperties;

typedef struct {
  int32_t sType;
  void *pNext;
  uint32_t minSubgroupSize, maxSubgroupSize, maxComputeWorkgroupSubgroups;
  uint32_t requiredSubgroupSizeStages;
  uint32_t inline_blocks[6], dot_products[30];
  uint64_t texel_alignments[4], maxBufferSize;
} VkPhysicalDeviceVulkan13Properties;

typedef struct {
  int32_t sType;
  void *pNext;
  int32_t driverID;
  char driverName[256], driverInfo[256];
  uint8_t conformanceVersion[4];
} VkPhysicalDeviceDriverProperties;

typedef struct {
  int32_t sType;
  void *pNext;
  uint32_t before_subgroups[7];
  uint32_t subgroupSizeControl, computeFullSubgroups, synchronization2;
  uint32_t after_synchronization[5];
} VkPhysicalDeviceVulkan13Features;

typedef struct {
  uint32_t queueFlags, queueCount, timestampValidBits, copy_granularity[3];
} VkQueueFamilyProperties;

typedef struct {
  uint32_t propertyFlags, heapIndex;
} VkMemoryType;

typedef struct {
  uint64_t size;
  uint32_t flags;
} VkMemoryHeap;

typedef struct {
  uint32_t memoryTypeCount;
  VkMemoryType memoryTypes[32];
  uint32_t memoryHeapCount;
  VkMemoryHeap memoryHeaps[16];
} VkPhysicalDeviceMemoryProperties;

typedef struct {
  int32_t sType;
  const void *pNext;
  uint32_t flags, queueFamilyIndex, queueCount;
  const float *pQueuePriorities;
} VkDeviceQueueCreateInfo;

typedef struct {
  int32_t sType;
  const void *pNext;
  uint32_t flags, queueCreateInfoCount;
  const VkDeviceQueueCreateInfo *pQueueCreateInfos;
  uint32_t enabledLayerCount;
  const char *const *ppEnabledLayerNames;
  uint32_t enabledExtensionCount;
  const char *const *ppEnabledExtensionNames;
  const void *pEnabledFeatures;
} VkDeviceCreateInfo;

typedef struct {
  int32_t sType;
  const void *pNext;
  uint32_t flags;
  uint64_t size;
  uint32_t usage;
  int32_t sharingMode;
  uint32_t queueFamilyIndexCount;
  const uint32_t *pQueueFamilyIndices;
} VkBufferCreateInfo;

typedef struct {
  uint64_t size, alignment;
  uint32_t memoryTypeBits;
} VkMemoryRequirements;

typedef struct {
  int32_t sType;
  const void *pNext;
  uint64_t allocationSize;
  uint32_t memoryTypeIndex;
} VkMemoryAllocateInfo;

typedef struct {
  int32_t sType;
  const void *pNext;
  uint32_t flags;
  size_t codeSize;
  const uint32_t *pCode;
} VkShaderModuleCreateInfo;

typedef struct {
  int32_t sType;
  const void *pNext;
  uint32_t flags;
  size_t initialDataSize;
  const void *pInitialData;
} VkPipelineCacheCreateInfo;

typedef struct {
  uint32_t binding;
  int32_t descriptorType;
  uint32_t descriptorCount, stageFlags;
  const void *pImmutableSamplers;
} VkDescriptorSetLayoutBinding;

typedef struct {
  int32_t sType;
  const void *pNext;
  uint32_t flags, bindingCount;
  const VkDescriptorSetLayoutBinding *pBindings;
} VkDescriptorSetLayoutCreateInfo;

typedef struct {
  uint32_t stageFlags, offset, size;
} VkPushConstantRange;

typedef struct {
  int32_t sType;
  const void *pNext;
  uint32_t flags, setLayoutCount;
  const VkDescriptorSetLayout *pSetLayouts;
  uint32_t pushConstantRangeCount;
  const VkPushConstantRange *pPushConstantRanges;
} VkPipelineLayoutCreateInfo;

typedef struct {
  uint32_t constantID, offset;
  size_t size;
} VkSpecializationMapEntry;

typedef struct {
  uint32_t mapEntryCount;
  const VkSpecializationMapEntry *pMapEntries;
  size_t dataSize;
  const void *pData;
} VkSpecializationInfo;

typedef struct {
  int32_t sType;
  const void *pNext;
  uint32_t flags, stage;
  VkShaderModule module;
  const char *pName;
  const VkSpecializationInfo *pSpecializationInfo;
} VkPipelineShaderStageCreateInfo;

typedef struct {
  int32_t sType;
  void *pNext;
  uint32_t requiredSubgroupSize;
} VkPipelineShaderStageRequiredSubgroupSizeCreateInfo;

typedef struct {
  int32_t sType;
  const void *pNext;
  uint32_t flags;
  VkPipelineShaderStageCreateInfo stage;
  VkPipelineLayout layout;
  VkPipeline basePipelineHandle;
  int32_t basePipelineIndex;
} VkComputePipelineCreateInfo;

typedef struct {
  int32_t type;
  uint32_t descriptorCount;
} VkDescriptorPoolSize;

typedef struct {
  int32_t sType;
  const void *pNext;
  uint32_t flags, maxSets, poolSizeCount;
  const VkDescriptorPoolSize *pPoolSizes;
} VkDescriptorPoolCreateInfo;

typedef struct {
  int32_t sType;
  const void *pNext;
  VkDescriptorPool descriptorPool;
  uint32_t descriptorSetCount;
  const VkDescriptorSetLayout *pSetLayouts;
} VkDescriptorSetAllocateInfo;

typedef struct {
  VkBuffer buffer;
  uint64_t offset, range;
} VkDescriptorBufferInfo;

typedef struct {
  int32_t sType;
  const void *pNext;
  VkDescriptorSet dstSet;
  uint32_t dstBinding, dstArrayElement, descriptorCount;
  int32_t descriptorType;
  const void *pImageInfo;
  const VkDescriptorBufferInfo *pBufferInfo;
  const void *pTexelBufferView;
} VkWriteDescriptorSet;

typedef struct {
  int32_t sType;
  const void *pNext;
  uint32_t flags, queueFamilyIndex;
} VkCommandPoolCreateInfo;

typedef struct {
  int32_t sType;
  const void *pNext;
  VkCommandPool commandPool;
  int32_t level;
  uint32_t commandBufferCount;
} VkCommandBufferAllocateInfo;

typedef struct {
  int32_t sType;
  const void *pNext;
  uint32_t flags;
  const void *pInheritanceInfo;
} VkCommandBufferBeginInfo;

typedef struct {
  int32_t sType;
  const void *pNext;
  uint64_t srcStageMask, srcAccessMask, dstStageMask, dstAccessMask;
} VkMemoryBarrier2;

typedef struct {
  int32_t sType;
  const void *pNext;
  uint32_t dependencyFlags, memoryBarrierCount;
  const VkMemoryBarrier2 *pMemoryBarriers;
  uint32_t bufferMemoryBarrierCount;
  const void *pBufferMemoryBarriers;
  uint32_t imageMemoryBarrierCount;
  const void *pImageMemoryBarriers;
} VkDependencyInfo;

typedef struct {
  uint64_t srcOffset, dstOffset, size;
} VkBufferCopy;

typedef struct {
  int32_t sType;
  const void *pNext;
  uint32_t flags;
  int32_t queryType;
  uint32_t queryCount, pipelineStatistics;
} VkQueryPoolCreateInfo;

typedef struct {
  int32_t sType;
  const void *pNext;
  uint32_t flags;
} VkFenceCreateInfo;

typedef struct {
  int32_t sType;
  const void *pNext;
  VkCommandBuffer commandBuffer;
  uint32_t deviceMask;
} VkCommandBufferSubmitInfo;

typedef struct {
  int32_t sType;
  const void *pNext;
  uint32_t flags, waitSemaphoreInfoCount;
  const void *pWaitSemaphoreInfos;
  uint32_t commandBufferInfoCount;
  const VkCommandBufferSubmitInfo *pCommandBufferInfos;
  uint32_t signalSemaphoreInfoCount;
  const void *pSignalSemaphoreInfos;
} VkSubmitInfo2;

/* Every function as F(result, name, parameters). Allocation callbacks are always NULL.
 */
#define VULKAN_GLOBAL_FUNCTIONS(F)                                                     \
  F(VkResult, vkEnumerateInstanceVersion, (uint32_t *))                                \
  F(VkResult, vkCreateInstance,                                                        \
    (const VkInstanceCreateInfo *, const void *, VkInstance *))

#define VULKAN_INSTANCE_FUNCTIONS(F)                                                   \
  F(void, vkDestroyInstance, (VkInstance, const void *))                               \
  F(VkResult, vkEnumeratePhysicalDevices,                                              \
    (VkInstance, uint32_t *, VkPhysicalDevice *))                                      \
  F(void, vkGetPhysicalDeviceProperties,                                               \
    (VkPhysicalDevice, VkPhysicalDeviceProperties *))                                  \
  F(void, vkGetPhysicalDeviceProperties2,                                              \
    (VkPhysicalDevice, VkPhysicalDeviceProperties2 *))                                 \
  F(void, vkGetPhysicalDeviceMemoryProperties,                                         \
    (VkPhysicalDevice, VkPhysicalDeviceMemoryProperties *))                            \
  F(void, vkGetPhysicalDeviceQueueFamilyProperties,                                    \
    (VkPhysicalDevice, uint32_t *, VkQueueFamilyProperties *))                         \
  F(VkResult, vkCreateDevice,                                                          \
    (VkPhysicalDevice, const VkDeviceCreateInfo *, const void *, VkDevice *))          \
  F(VkFunction, vkGetDeviceProcAddr, (VkDevice, const char *))

#define VULKAN_DEVICE_FUNCTIONS(F)                                                     \
  F(void, vkDestroyDevice, (VkDevice, const void *))                                   \
  F(VkResult, vkDeviceWaitIdle, (VkDevice))                                            \
  F(void, vkGetDeviceQueue, (VkDevice, uint32_t, uint32_t, VkQueue *))                 \
  F(VkResult, vkCreateBuffer,                                                          \
    (VkDevice, const VkBufferCreateInfo *, const void *, VkBuffer *))                  \
  F(void, vkDestroyBuffer, (VkDevice, VkBuffer, const void *))                         \
  F(void, vkGetBufferMemoryRequirements, (VkDevice, VkBuffer, VkMemoryRequirements *)) \
  F(VkResult, vkAllocateMemory,                                                        \
    (VkDevice, const VkMemoryAllocateInfo *, const void *, VkDeviceMemory *))          \
  F(void, vkFreeMemory, (VkDevice, VkDeviceMemory, const void *))                      \
  F(VkResult, vkBindBufferMemory, (VkDevice, VkBuffer, VkDeviceMemory, uint64_t))      \
  F(VkResult, vkMapMemory,                                                             \
    (VkDevice, VkDeviceMemory, uint64_t, uint64_t, uint32_t, void **))                 \
  F(VkResult, vkCreateShaderModule,                                                    \
    (VkDevice, const VkShaderModuleCreateInfo *, const void *, VkShaderModule *))      \
  F(void, vkDestroyShaderModule, (VkDevice, VkShaderModule, const void *))             \
  F(VkResult, vkCreateDescriptorSetLayout,                                             \
    (VkDevice, const VkDescriptorSetLayoutCreateInfo *, const void *,                  \
     VkDescriptorSetLayout *))                                                         \
  F(void, vkDestroyDescriptorSetLayout,                                                \
    (VkDevice, VkDescriptorSetLayout, const void *))                                   \
  F(VkResult, vkCreatePipelineLayout,                                                  \
    (VkDevice, const VkPipelineLayoutCreateInfo *, const void *, VkPipelineLayout *))  \
  F(void, vkDestroyPipelineLayout, (VkDevice, VkPipelineLayout, const void *))         \
  F(VkResult, vkCreatePipelineCache,                                                   \
    (VkDevice, const VkPipelineCacheCreateInfo *, const void *, VkPipelineCache *))    \
  F(VkResult, vkGetPipelineCacheData, (VkDevice, VkPipelineCache, size_t *, void *))   \
  F(void, vkDestroyPipelineCache, (VkDevice, VkPipelineCache, const void *))           \
  F(VkResult, vkCreateComputePipelines,                                                \
    (VkDevice, VkPipelineCache, uint32_t, const VkComputePipelineCreateInfo *,         \
     const void *, VkPipeline *))                                                      \
  F(void, vkDestroyPipeline, (VkDevice, VkPipeline, const void *))                     \
  F(VkResult, vkCreateDescriptorPool,                                                  \
    (VkDevice, const VkDescriptorPoolCreateInfo *, const void *, VkDescriptorPool *))  \
  F(void, vkDestroyDescriptorPool, (VkDevice, VkDescriptorPool, const void *))         \
  F(VkResult, vkResetDescriptorPool, (VkDevice, VkDescriptorPool, uint32_t))           \
  F(VkResult, vkAllocateDescriptorSets,                                                \
    (VkDevice, const VkDescriptorSetAllocateInfo *, VkDescriptorSet *))                \
  F(void, vkUpdateDescriptorSets,                                                      \
    (VkDevice, uint32_t, const VkWriteDescriptorSet *, uint32_t, const void *))        \
  F(VkResult, vkCreateCommandPool,                                                     \
    (VkDevice, const VkCommandPoolCreateInfo *, const void *, VkCommandPool *))        \
  F(void, vkDestroyCommandPool, (VkDevice, VkCommandPool, const void *))               \
  F(VkResult, vkResetCommandPool, (VkDevice, VkCommandPool, uint32_t))                 \
  F(VkResult, vkAllocateCommandBuffers,                                                \
    (VkDevice, const VkCommandBufferAllocateInfo *, VkCommandBuffer *))                \
  F(VkResult, vkBeginCommandBuffer,                                                    \
    (VkCommandBuffer, const VkCommandBufferBeginInfo *))                               \
  F(VkResult, vkEndCommandBuffer, (VkCommandBuffer))                                   \
  F(VkResult, vkCreateQueryPool,                                                       \
    (VkDevice, const VkQueryPoolCreateInfo *, const void *, VkQueryPool *))            \
  F(void, vkDestroyQueryPool, (VkDevice, VkQueryPool, const void *))                   \
  F(VkResult, vkGetQueryPoolResults,                                                   \
    (VkDevice, VkQueryPool, uint32_t, uint32_t, size_t, void *, uint64_t, uint32_t))   \
  F(VkResult, vkCreateFence,                                                           \
    (VkDevice, const VkFenceCreateInfo *, const void *, VkFence *))                    \
  F(void, vkDestroyFence, (VkDevice, VkFence, const void *))                           \
  F(VkResult, vkResetFences, (VkDevice, uint32_t, const VkFence *))                    \
  F(VkResult, vkWaitForFences,                                                         \
    (VkDevice, uint32_t, const VkFence *, uint32_t, uint64_t))                         \
  F(VkResult, vkQueueSubmit2, (VkQueue, uint32_t, const VkSubmitInfo2 *, VkFence))     \
  F(void, vkCmdPipelineBarrier2, (VkCommandBuffer, const VkDependencyInfo *))          \
  F(void, vkCmdResetQueryPool, (VkCommandBuffer, VkQueryPool, uint32_t, uint32_t))     \
  F(void, vkCmdWriteTimestamp2, (VkCommandBuffer, uint64_t, VkQueryPool, uint32_t))    \
  F(void, vkCmdCopyBuffer,                                                             \
    (VkCommandBuffer, VkBuffer, VkBuffer, uint32_t, const VkBufferCopy *))             \
  F(void, vkCmdFillBuffer, (VkCommandBuffer, VkBuffer, uint64_t, uint64_t, uint32_t))  \
  F(void, vkCmdBindPipeline, (VkCommandBuffer, int32_t, VkPipeline))                   \
  F(void, vkCmdBindDescriptorSets,                                                     \
    (VkCommandBuffer, int32_t, VkPipelineLayout, uint32_t, uint32_t,                   \
     const VkDescriptorSet *, uint32_t, const uint32_t *))                             \
  F(void, vkCmdPushConstants,                                                          \
    (VkCommandBuffer, VkPipelineLayout, uint32_t, uint32_t, uint32_t, const void *))   \
  F(void, vkCmdDispatch, (VkCommandBuffer, uint32_t, uint32_t, uint32_t))              \
  F(void, vkCmdDispatchIndirect, (VkCommandBuffer, VkBuffer, uint64_t))
#endif
