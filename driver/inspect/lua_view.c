#include "../../semantics/types/view_internal.h"

void type_views_lua(ZxRuntime *runtime, FILE *out) {
  Views v;
  if (!view_start(&v, runtime, NULL, 0)) {
    return;
  }
  ZxProgram *p = v.p;
  ZxModule *m = &p->modules[p->root];
  fputs("-- Generated from the ZX01 image descriptor table.\n"
        "-- A named type is written out where it first appears.\n",
        out);
  uint32_t budget = TYPE_RECORDS_BUDGET;
  unsigned char *written = view_grow(NULL, p->descriptor_words + 1, 1);
  memset(written, 0, p->descriptor_words + 1);
  for (uint32_t i = 0; i < m->export_count; i++) {
    ZxExport *e = &m->exports[i];
    if (e->descriptor == UINT32_MAX || e->descriptor >= p->descriptor_words) {
      continue;
    }
    char *name = view_text(&v, e->name);
    fputs("-- ", out);
    if (view_identifier(name)) {
      fputs(name, out);
    } else {
      view_quoted_text(&v, e->name, out);
    }
    fputs(": ", out);
    free(name);
    type_records_print(runtime, e->descriptor, &budget, written, out);
    fputc('\n', out);
  }
  free(written);
  view_finish(&v);
}
