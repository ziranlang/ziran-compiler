#include "../../semantics/types/view_internal.h"

static const char *c_type(uint32_t at, ZxProgram *p) {
  if (at >= p->descriptor_words) {
    return "void *";
  }
  uint32_t tag = p->descriptors[at] & TYPE_RECORD_TAG_MASK;
  if (tag == ZX_TYPE_ALIAS) {
    return c_type(p->descriptors[at + 2], p);
  }
  if (tag == ZX_TYPE_LITERAL) {
    return p->descriptors[at + 1] == 1 ? "double" : "const char *";
  }
  if (tag != ZX_TYPE_SCALAR) {
    return "void *";
  }
  switch (p->descriptors[at + 1]) {
  case 0:
    return "void";
  case 1:
    return "double";
  case 2:
    return "int";
  case 3:
    return "const char *";
  default:
    return "void *";
  }
}

void type_views_header(ZxRuntime *runtime, FILE *out) {
  Views v;
  if (!view_start(&v, runtime, NULL, 0)) {
    return;
  }
  ZxProgram *p = v.p;
  ZxModule *m = &p->modules[p->root];
  fputs("/* Generated from the ZX01 image descriptor table. Numbers pass as\n"
        "   double, booleans as int and strings as const char *; every other\n"
        "   shape crosses as an opaque handle through the runtime's value\n"
        "   API. A named type is written out where it first appears. */\n#include "
        "<stdint.h>\n\n",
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
    if (!view_identifier(name)) {
      free(name); /* C has no way to name it. */
      continue;
    }
    fputs("/* ", out);
    type_records_print(runtime, e->descriptor, &budget, written, out);
    fprintf(out, " */\nextern %s %s(", c_type(e->descriptor, p), name);
    if ((p->descriptors[e->descriptor] & TYPE_RECORD_TAG_MASK) == ZX_TYPE_FUNCTION) {
      uint32_t at = e->descriptor, count = p->descriptors[at + 1];
      uint32_t flags_at = at + 3 + count;
      int packed =
          flags_at < p->descriptor_words && (p->descriptors[flags_at] & 2) != 0;
      for (uint32_t k = 0; k < count; k++) {
        if (k) {
          fputs(", ", out);
        }
        fprintf(out, "%s arg%u", c_type(p->descriptors[at + 2 + k], p), k);
      }
      if (packed) {
        /* The packed-arguments bit: the callable accepts any count. */
        fputs(count ? ", ..." : "...", out);
      } else if (!count) {
        fputs("void", out);
      }
    } else {
      fputs("void", out);
    }
    fputs(");\n", out);
    free(name);
  }
  free(written);
  view_finish(&v);
}
