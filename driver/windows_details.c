/* What Windows shows about a program: its icon, and the version, name and publisher
   under Properties. They are a resource, which the linker takes from an object file
   with one .rsrc section. */
#define _GNU_SOURCE
#include "windows_details.h"
#include "../codegen/native/native_emit.h"
#include "packages/packages.h"
#include "png.h"
#include <string.h>

enum { SMALLEST_SOURCE = 256, ICON = 3, ICON_GROUP = 14, VERSION = 16 };

/* What Explorer, the title bar and the taskbar ask for at 100 to 250 %. */
static const unsigned icon_sizes[] = {16, 20, 24, 32, 40, 48, 64, 128, 256};
#define ICONS (sizeof icon_sizes / sizeof *icon_sizes)

typedef struct {
  Arena *arena;
  unsigned char *data;
  size_t length, capacity;
} Bytes;

static void append(Bytes *b, const void *data, size_t length) {
  if (!length) {
    return;
  }
  if (length > b->capacity - b->length) {
    size_t capacity = (b->length + length) * 2;
    unsigned char *larger = source_alloc(b->arena, capacity);
    if (b->length) {
      memcpy(larger, b->data, b->length);
    }
    b->data = larger;
    b->capacity = capacity;
  }
  memcpy(b->data + b->length, data, length);
  b->length += length;
}

static void number(Bytes *b, uint32_t value, size_t size) {
  unsigned char bytes[4];
  for (size_t i = 0; i < size; i++) {
    bytes[i] = (unsigned char)(value >> 8 * i);
  }
  append(b, bytes, size);
}

static void align(Bytes *b) {
  static const unsigned char zeros[3];
  append(b, zeros, -b->length & 3);
}

/* UTF-8 as UTF-16 with its final zero. Returns the number of units. */
static unsigned text(Bytes *b, const char *utf8) {
  const unsigned char *c = (const unsigned char *)utf8;
  size_t start = b->length;
  while (*c) {
    unsigned follow = *c < 0x80 ? 0 : *c < 0xe0 ? 1 : *c < 0xf0 ? 2 : 3;
    uint32_t point = follow ? *c & (0x3fu >> follow) : *c;
    for (c++; follow-- && *c; c++) {
      point = point << 6 | (*c & 0x3f);
    }
    if (point > 0xffff) {
      number(b, 0xd800 + ((point - 0x10000) >> 10), 2);
      point = 0xdc00 + ((point - 0x10000) & 0x3ff);
    }
    number(b, point, 2);
  }
  number(b, 0, 2);
  return (unsigned)(b->length - start) / 2;
}

/* A part of the version resource starts with its own length, which END fills in. */
static size_t begin(Bytes *b, const char *key, unsigned value_length, unsigned type) {
  align(b);
  size_t start = b->length;
  number(b, 0, 2);
  number(b, value_length, 2);
  number(b, type, 2);
  text(b, key);
  align(b);
  return start;
}

static void end(Bytes *b, size_t start) {
  size_t length = b->length - start;
  b->data[start] = (unsigned char)length;
  b->data[start + 1] = (unsigned char)(length >> 8);
}

static void entry(Bytes *b, const char *key, const char *value) {
  if (!value) {
    return;
  }
  size_t start = begin(b, key, 0, 1);
  unsigned units = text(b, value);
  b->data[start + 2] = (unsigned char)units;
  b->data[start + 3] = (unsigned char)(units >> 8);
  end(b, start);
}

typedef struct {
  const char *manifest, *name, *publisher, *version, *file;
  uint16_t numbers[4];
} Details;

static void read_version(Details *details, int line) {
  const char *c = details->version;
  for (int i = 0; i < 4; i++) {
    unsigned value = 0;
    size_t digits = strspn(c, "0123456789");
    for (size_t j = 0; j < digits && value <= 0xffff; j++) {
      value = value * 10 + (unsigned)(c[j] - '0');
    }
    c += digits;
    if (!digits || value > 0xffff || (*c && *c != '.')) {
      break;
    }
    details->numbers[i] = (uint16_t)value;
    if (!*c++) {
      return;
    }
  }
  zx_error("%s:%d: version \"%s\" is not one to four numbers up to 65535 with dots "
           "between them, such as 1.2.0",
           details->manifest, line, details->version);
}

static Bytes version_resource(Arena *arena, const Details *details) {
  Bytes b = {.arena = arena};
  size_t all = begin(&b, "VS_VERSION_INFO", 52, 0);
  number(&b, 0xfeef04bd, 4);
  number(&b, 0x10000, 4);
  for (int i = 0; i < 2; i++) { /* the version of the file, then of the product */
    number(&b, (uint32_t)details->numbers[0] << 16 | details->numbers[1], 4);
    number(&b, (uint32_t)details->numbers[2] << 16 | details->numbers[3], 4);
  }
  static const uint32_t kind[] = {0x3f, 0, 0x40004, 1, 0, 0, 0}; /* a Windows program */
  for (size_t i = 0; i < sizeof kind / sizeof *kind; i++) {
    number(&b, kind[i], 4);
  }
  size_t strings = begin(&b, "StringFileInfo", 0, 1),
         table = begin(&b, "000004B0", 0, 1); /* any language, in Unicode */
  entry(&b, "CompanyName", details->publisher);
  entry(&b, "FileDescription", details->name);
  entry(&b, "FileVersion", details->version);
  entry(&b, "OriginalFilename", details->file);
  entry(&b, "ProductName", details->name);
  entry(&b, "ProductVersion", details->version);
  end(&b, table);
  end(&b, strings);
  size_t variables = begin(&b, "VarFileInfo", 0, 1),
         translation = begin(&b, "Translation", 4, 0);
  number(&b, 0x04b00000, 4);
  end(&b, translation);
  end(&b, variables);
  end(&b, all);
  if (b.length > 0xffff) {
    zx_error("%s: name and publisher are too long", details->manifest);
  }
  return b;
}

/* One size as a bitmap from the bottom up, with a mask for displays of few colors. */
static Bytes icon_resource(Arena *arena, const PngPicture *source, unsigned size) {
  Bytes b = {.arena = arena};
  const unsigned char *pixels = png_shrink(arena, source, size, size);
  unsigned mask_row = (size + 31) / 32 * 4;
  const uint32_t header[] = {
      40, size, 2 * size, 32u << 16 | 1, 0, size * (4 * size + mask_row), 0, 0, 0, 0};
  for (size_t i = 0; i < sizeof header / sizeof *header; i++) {
    number(&b, header[i], 4);
  }
  for (unsigned y = size; y--;) {
    for (unsigned x = 0; x < size; x++) {
      const unsigned char *p = pixels + (y * size + x) * 4;
      const unsigned char bgra[] = {p[2], p[1], p[0], p[3]};
      append(&b, bgra, 4);
    }
  }
  for (unsigned y = size; y--;) {
    unsigned char row[256 / 8] = {0};
    for (unsigned x = 0; x < size; x++) {
      if (pixels[(y * size + x) * 4 + 3] < 128) {
        row[x / 8] |= (unsigned char)(0x80 >> x % 8);
      }
    }
    append(&b, row, mask_row);
  }
  return b;
}

typedef struct {
  unsigned type, id;
  Bytes bytes;
} Resource;

/* Folders for the types, numbers and languages, then a table of the contents. The
   linker adds the section's address to the fields listed in RELOCATIONS. */
static Bytes resource_section(Arena *arena, const Resource *all, size_t count,
                              Bytes *relocations) {
  Bytes b = {.arena = arena};
  size_t types = 0;
  for (size_t i = 0; i < count; i++) {
    types += !i || all[i].type != all[i - 1].type;
  }
  const uint32_t folder = 0x80000000;
  size_t names = 16 + 8 * types, languages = names + 16 * types + 8 * count,
         table = languages + 24 * count, content = table + 16 * count;
  static const unsigned char head[12];
  append(&b, head, sizeof head);
  number(&b, (uint32_t)types << 16, 4);
  size_t next = names;
  for (size_t i = 0; i < count; i++) {
    if (!i || all[i].type != all[i - 1].type) {
      number(&b, all[i].type, 4);
      number(&b, folder | (uint32_t)next, 4);
      next += 16;
    }
    next += 8;
  }
  for (size_t i = 0; i < count; i++) {
    if (!i || all[i].type != all[i - 1].type) {
      size_t same = 1;
      while (i + same < count && all[i + same].type == all[i].type) {
        same++;
      }
      append(&b, head, sizeof head);
      number(&b, (uint32_t)same << 16, 4);
    }
    number(&b, all[i].id, 4);
    number(&b, folder | (uint32_t)(languages + 24 * i), 4);
  }
  for (size_t i = 0; i < count; i++) {
    append(&b, head, sizeof head);
    number(&b, 1u << 16, 4);
    number(&b, 0, 4);
    number(&b, (uint32_t)(table + 16 * i), 4);
  }
  for (size_t i = 0; i < count; i++) {
    number(relocations, (uint32_t)b.length, 4);
    number(relocations, 0, 4);
    number(relocations, 3, 2); /* relative to where the program is loaded */
    number(&b, (uint32_t)content, 4);
    number(&b, (uint32_t)all[i].bytes.length, 4);
    append(&b, head, 8);
    content += (all[i].bytes.length + 3) & ~(size_t)3;
  }
  for (size_t i = 0; i < count; i++) {
    append(&b, all[i].bytes.data, all[i].bytes.length);
    align(&b);
  }
  return b;
}

static void write_object(Arena *arena, const char *path, const Resource *all,
                         size_t count) {
  Bytes relocations = {.arena = arena}, b = {.arena = arena};
  Bytes section = resource_section(arena, all, count, &relocations);
  const size_t start = 60;
  number(&b, 1u << 16 | 0x8664, 4); /* x86-64, one section */
  number(&b, 0, 4);
  number(&b, (uint32_t)(start + section.length + relocations.length), 4);
  number(&b, 1, 4); /* one symbol */
  number(&b, 0, 4);
  append(&b, ".rsrc\0\0", 8);
  number(&b, 0, 4);
  number(&b, 0, 4);
  number(&b, (uint32_t)section.length, 4);
  number(&b, (uint32_t)start, 4);
  number(&b, (uint32_t)(start + section.length), 4);
  number(&b, 0, 4);
  number(&b, (uint32_t)count, 4);
  number(&b, 0x40300040, 4); /* data to read, aligned to four bytes */
  append(&b, section.data, section.length);
  append(&b, relocations.data, relocations.length);
  append(&b, ".rsrc\0\0", 8);
  number(&b, 0, 4);
  number(&b, 1, 4); /* in section 1 */
  number(&b, 3, 2); /* static, nothing follows */
  number(&b, 4, 4); /* no longer names */
  FILE *file = zx_open_output(NULL, path);
  if (fwrite(b.data, 1, b.length, file) != b.length) {
    zx_error("cannot write %s", path);
  }
  zx_finish_output(file);
}

static PngPicture read_icon(Driver *d, const Details *details, const char *icon,
                            int line) {
  if (!package_subpath(icon)) {
    zx_error("%s:%d: icon \"%s\" is not a file inside the project", details->manifest,
             line, icon);
  }
  const char *path = driver_path(d, d->project_root, icon);
  if (!host_readable(path)) {
    zx_error("%s:%d: cannot read the icon %s", details->manifest, line, icon);
  }
  size_t length;
  const char *bytes = driver_read(d, path, &length);
  PngPicture picture;
  const char *wrong =
      png_read(&d->arena, (const unsigned char *)bytes, length, &picture);
  if (wrong) {
    zx_error("%s:%d: the icon %s %s", details->manifest, line, icon, wrong);
  }
  if (picture.width != picture.height || picture.width < SMALLEST_SOURCE) {
    zx_error("%s:%d: the icon %s has %u by %u pixels. It must be square, with at least "
             "%d by %d",
             details->manifest, line, icon, picture.width, picture.height,
             SMALLEST_SOURCE, SMALLEST_SOURCE);
  }
  return picture;
}

static char *field(Driver *d, const char *name, int *line) {
  return package_detail(d->runtime, &d->arena, d->project_root, name, line);
}

const char *driver_windows_details(Driver *d, const char *program,
                                   const char *scratch) {
  if (!d->project_root) {
    return NULL;
  }
  int icon_line, version_line, line;
  const char *icon = field(d, "icon", &icon_line);
  Details details = {.manifest = driver_path(d, d->project_root, PACKAGE_MANIFEST),
                     .publisher = field(d, "publisher", &line),
                     .version = field(d, "version", &version_line)};
  if (!icon && !details.publisher && !details.version) {
    return NULL;
  }
  if (details.version) {
    read_version(&details, version_line);
  }
  for (const char *c = details.file = program; *c; c++) {
    if (*c == '/' || *c == '\\') {
      details.file = c + 1;
    }
  }
  details.name = field(d, "name", &line);
  if (!details.name) {
    const char *dot = strrchr(details.file, '.');
    details.name =
        source_text(&d->arena, details.file,
                    dot ? (size_t)(dot - details.file) : strlen(details.file));
  }
  Resource resources[ICONS + 2];
  size_t count = 0;
  if (icon) {
    PngPicture picture = read_icon(d, &details, icon, icon_line);
    Bytes group = {.arena = &d->arena};
    number(&group, 1u << 16, 4);
    number(&group, ICONS, 2);
    for (; count < ICONS; count++) {
      unsigned size = icon_sizes[count], id = (unsigned)count + 1;
      resources[count] = (Resource){ICON, id, icon_resource(&d->arena, &picture, size)};
      number(&group, (size & 255) << 8 | (size & 255), 4); /* 0 stands for 256 */
      number(&group, 32u << 16 | 1, 4);
      number(&group, (uint32_t)resources[count].bytes.length, 4);
      number(&group, id, 2);
    }
    resources[count++] = (Resource){ICON_GROUP, 1, group};
  }
  resources[count++] = (Resource){VERSION, 1, version_resource(&d->arena, &details)};
  const char *object = driver_path(d, scratch, "details.o");
  write_object(&d->arena, object, resources, count);
  return object;
}
