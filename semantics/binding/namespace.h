#ifndef ZIRAN_ECMASCRIPT_NAMESPACE_H
#define ZIRAN_ECMASCRIPT_NAMESPACE_H

#include <string.h>

/* A computed import can reach an eager module without a literal import edge. */
static inline int javascript_namespace_source(const char *path) {
  const char *ext = strrchr(path, '.');
  return ext && (!strcmp(ext, ".js") || !strcmp(ext, ".mjs") || !strcmp(ext, ".jsx") ||
                 !strcmp(ext, ".ts") || !strcmp(ext, ".tsx") || !strcmp(ext, ".mts") ||
                 !strcmp(ext, ".cts"));
}

/* Module namespace keys compare by UTF-16 code unit, including unpaired
   surrogates. Move the complete export record to preserve live bindings. */
static inline int namespace_before(const ZxHeap *a, const ZxHeap *b) {
  size_t n = a->length < b->length ? a->length : b->length;
  for (size_t i = 0; i < n; ++i) {
    if (a->text[i] != b->text[i]) {
      return a->text[i] < b->text[i];
    }
  }
  return a->length < b->length;
}

static inline void javascript_namespace_order(ZxModule *module,
                                              const ZxValue *strings) {
  for (uint32_t i = 1; i < module->export_count; ++i) {
    ZxExport item = module->exports[i];
    uint32_t j = i;
    while (j && namespace_before(strings[item.name].heap,
                                 strings[module->exports[j - 1].name].heap)) {
      module->exports[j] = module->exports[j - 1];
      --j;
    }
    module->exports[j] = item;
  }
}

#endif
