/* The compiler already has the verified final image. Send only what the web
 * packager needs to select providers and cut the engine, never the code graph.
 * Pages that compile a JS bundle still need the graph in tools/web/build.ts. */
#ifndef ZIRAN_WEB_INPUTS_H
#define ZIRAN_WEB_INPUTS_H

enum { WEB_PARTS = 0xfff };

typedef struct {
  unsigned char operations[WEB_PARTS], builtins[WEB_PARTS], methods[WEB_PARTS];
  unsigned char values[ZX_PART_HOSTED + 1];
  int dynamic, async, graph, zone, document_engine, document_native, stock_page;
  const char *provider;
  unsigned char stock_mode;
  const unsigned char *stock_wasm;
  size_t stock_length;
} WebParts;

static void web_method(WebParts *parts, uint32_t core) {
  if (core < WEB_PARTS) {
    parts->methods[core] = 1;
    if (core >= 192 && core < 232) {
      parts->methods[core - 64] = 1;
    }
  }
}

/* Match METHOD_DEFINE's packed text and four-operand registrations. Read
 * arguments before replacing a definition, including calls in place. */
static void web_methods(WebParts *parts, const ZxProgram *p, const ZxFunction *fn) {
  const ZxInstruction **defs = calloc(fn->registers, sizeof(*defs));
  if (!defs && fn->registers) {
    zx_error("cannot allocate web method definitions");
  }
  for (uint32_t i = 0; i < fn->length && !parts->dynamic; i++) {
    const ZxInstruction *op = fn->code + i;
    const uint32_t *a = op->args;
    const ZxInstruction *callee = op->op == ZX_OP_CALL ? defs[a[1]] : NULL;
    if (callee && callee->op == ZX_OP_BUILTIN &&
        callee->args[1] == ZX_BUILTIN_METHOD_DEFINE) {
      for (uint32_t j = 2; j < op->count; j += 4) {
        const ZxInstruction *def = defs[a[j]];
        if (def && def->op == ZX_OP_NUMBER) {
          uint64_t bits = def->args[1] | ((uint64_t)def->args[2] << 32);
          double n;
          memcpy(&n, &bits, sizeof(n));
          if (n >= 0 && n < WEB_PARTS && n == (uint32_t)n) {
            web_method(parts, (uint32_t)n);
          }
        } else if (def && def->op == ZX_OP_STRING) {
          const ZxHeap *text = p->strings[def->args[1]].heap;
          for (size_t k = 0; k + 1 < text->length; k++) {
            if (text->text[k] >= 256) {
              web_method(parts, text->text[k++] - 256);
            }
          }
        } else {
          parts->dynamic = 1;
          memset(parts->methods, 1, sizeof(parts->methods));
          break;
        }
      }
    }
    if (op->count && a[0] < fn->registers) {
      defs[a[0]] = op;
    }
  }
  free(defs);
}

static void web_indices(FILE *out, const char *key, const unsigned char *set,
                        uint32_t count) {
  fprintf(out, ",\"%s\":[", key);
  const char *separator = "";
  for (uint32_t i = 0; i < count; i++) {
    if (set[i]) {
      fprintf(out, "%s%u", separator, i);
      separator = ",";
    }
  }
  fputc(']', out);
}

typedef struct {
  const char *directory, *natives, *prepare, *services;
  int extended, opens;
} WebStock;

static int web_ascii_at(const ZxHeap *, size_t, const char *);
static int web_stock(Driver *, const WebStock *, const char *, ZxRuntime *, WebParts *,
                     const unsigned char *, int, const unsigned char *);

static void write_web_inputs(Driver *d, ZxRuntime *image, const char *scratch,
                             WebParts *selected, const WebStock *stock,
                             const unsigned char *units, int editing) {
  const ZxProgram *p = &image->program;
  WebParts parts = {0};
  unsigned char *names = calloc(p->string_count, 2);
  if (!names) {
    zx_error("cannot allocate web input names");
  }
  unsigned char *services = names + p->string_count;
  for (uint32_t i = 0; i < p->function_count; i++) {
    zx_ready_function(image, i);
    const ZxFunction *fn = p->functions + i;
    parts.async |= fn->result == ZX_RESULT_ASYNC;
    int defines = 0, absent = 0, bytes = 0;
    for (uint32_t j = 0; j < fn->length; j++) {
      const ZxInstruction *ins = fn->code + j;
      const uint32_t *a = ins->args;
      parts.operations[ins->op] = 1;
      switch (ins->op) {
      case ZX_OP_NATIVE:
        if (!zx_page_question(p, ins, fn->length - j)) {
          if (zx_html_binding(p->strings[a[1]].heap)) {
            parts.graph = 1;
          } else {
            parts.document_native = 1;
          }
          names[a[1]] = 1;
          const ZxHeap *name = p->strings[a[1]].heap;
          absent |= web_absent_native(name);
          parts.zone |= name->length == 13 && web_ascii_at(name, 0, "time.zoneFile");
        }
        break;
      case ZX_OP_TYPED_MEMORY:
        bytes |= a[1] == ZX_MEMORY_BYTES;
        break;
      case ZX_OP_SERVICE:
      case ZX_OP_VALUE_SERVICE:
        services[a[1]] = 1;
        break;
      case ZX_OP_BUILTIN:
        if (a[1] == ZX_BUILTIN_DOM_PARSER || a[1] == ZX_BUILTIN_PARSE_HTML_UNSAFE ||
            a[1] == ZX_BUILTIN_QUERY_SELECTOR || a[1] == ZX_BUILTIN_ELEMENT_BY_ID) {
          parts.graph = 1;
        }
        parts.document_engine |= !browser_builtin(a[1]) &&
                                 a[1] != ZX_BUILTIN_FIBER_RESUME &&
                                 a[1] != ZX_BUILTIN_FIBER_YIELD;
        parts.builtins[a[1]] = 1;
        defines |= a[1] == ZX_BUILTIN_METHOD_DEFINE;
        break;
      case ZX_OP_ARITH:
        parts.values[ZX_PART_POWER] |= a[1] == 5;
        break;
      case ZX_OP_CLOSURE:
      case ZX_OP_JUMP:
      case ZX_OP_BRANCH:
        parts.values[ZX_PART_LIVE] |=
            ins->op == ZX_OP_CLOSURE || a[ins->op == ZX_OP_BRANCH] <= j;
        break;
      }
    }
    parts.document_engine |= bytes && !absent;
    if (defines && !parts.dynamic) {
      web_methods(&parts, p, fn);
    }
  }
  *selected = parts;
  if ((stock &&
       web_stock(d, stock, scratch, image, selected, units, editing, services)) ||
      (editing && !(stock && stock->prepare))) {
    free(names);
    return;
  }
  if (stock && stock->prepare && !selected->provider) {
    zx_error("cannot prepare a web pack for this provider selection");
  }
  const char *file = driver_path(d, scratch, "web-inputs.json");
  FILE *out = fopen(file, "wb");
  if (!out) {
    zx_error("cannot create %s", file);
  }
  /* Document users need the graph to select the executor. Keep the complete
   * part sets here in case that selection requires the Wasm engine. */
  const char *runner = driver_environment(d, "ZIRAN_WEB_RUNNER");
  if (parts.graph && !(runner && !strcmp(runner, "1"))) {
    if (selected->provider) {
      fprintf(out, "{\"graph\":true,\"document\":\"%s\"}", selected->provider);
    } else {
      fputs("{\"graph\":true}", out);
    }
  } else {
    fprintf(out, "{\"view\":%d,\"root\":%u,\"asyncResult\":%s,\"modules\":[", p->view,
            p->root, parts.async ? "true" : "false");
    for (uint32_t i = 0; i < p->module_count; i++) {
      const ZxModule *mod = p->modules + i;
      fprintf(out, "%s{\"exports\":[", i ? "," : "");
      for (uint32_t j = 0; j < mod->export_count; j++) {
        fprintf(out, "%s{\"name\":%u}", j ? "," : "", mod->exports[j].name);
      }
      fputs("]}", out);
    }
    fputs("],\"strings\":[", out);
    /* Preserve every UTF-16 code unit, including lone surrogates. */
    for (uint32_t i = 0; i < p->string_count; i++) {
      const ZxHeap *text = p->strings[i].heap;
      fputs(i ? ",\"" : "\"", out);
      for (size_t j = 0; j < text->length; j++) {
        unsigned c = text->text[j];
        if (c >= 32 && c < 127 && c != '"' && c != '\\') {
          fputc(c, out);
        } else {
          fprintf(out, "\\u%04x", c);
        }
      }
      fputc('"', out);
    }
    fputc(']', out);
    if (selected->provider) {
      fprintf(out, ",\"provider\":\"%s\"", selected->provider);
    }
    web_indices(out, "natives", names, p->string_count);
    web_indices(out, "services", services, p->string_count);
    web_indices(out, "operations", parts.operations, WEB_PARTS);
    web_indices(out, "builtins", parts.builtins, WEB_PARTS);
    web_indices(out, "methods", parts.methods, WEB_PARTS);
    web_indices(out, "values", parts.values, sizeof(parts.values));
    fputc('}', out);
  }
  free(names);
  int failed = ferror(out);
  if (fclose(out) || failed) {
    zx_error("cannot write %s", file);
  }
}
#endif
