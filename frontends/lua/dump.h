/* Portable pretokenized chunks. The decoder accepts data tokens only, never
 * host pointers, opcodes, slot indices or arbitrary ZX instructions. */
static void dump_word(Buffer *b, uint64_t value, unsigned bytes) {
  for (unsigned i = 0; i < bytes; i++, value >>= 8) {
    put(b, (char)value);
  }
}

static void dump_kind(Buffer *b, int kind) {
  dump_word(b, kind, 2);
}

static void dump_text(Buffer *b, int kind, const char *text, size_t length) {
  if (length > UINT32_MAX) {
    zx_error("Lua token too long");
  }
  dump_kind(b, kind);
  dump_word(b, length, 4);
  for (size_t i = 0; i < length; i++) {
    put(b, text[i]);
  }
}

static void dump_name(Buffer *b, const char *name) {
  dump_text(b, LUA_TOKEN_NAME, name, strlen(name));
}

static uint64_t read_word(LuaLexer *l, unsigned bytes) {
  if (bytes > l->source->length - l->at) {
    source_error(l->source, l->at, "truncated binary chunk");
  }
  uint64_t bits = 0;
  for (unsigned i = 0; i < bytes; i++) {
    bits |= (uint64_t)(unsigned char)l->source->text[l->at++] << (8 * i);
  }
  return bits;
}

static void scan_binary(LuaLexer *l) {
  LuaToken *t = &l->token;
  *t = (LuaToken){.start = l->at};
  t->kind = (int)read_word(l, 2);
  if (t->kind == LUA_TOKEN_END) {
    if (l->at != l->source->length) {
      source_error(l->source, t->start, "trailing binary data");
    }
  } else if (t->kind == LUA_TOKEN_NAME || t->kind == LUA_TOKEN_STRING) {
    t->length = read_word(l, 4);
    if (t->length > l->source->length - l->at) {
      source_error(l->source, t->start, "truncated binary string");
    }
    t->text = source_text(l->source->arena, l->source->text + l->at, t->length);
    l->at += t->length;
    if (t->kind == LUA_TOKEN_NAME) {
      if (!t->length) {
        source_error(l->source, t->start, "empty binary name");
      }
      for (size_t i = 0; i < t->length; i++) {
        if (!is_name_start(t->text[i]) && !(i && is_digit(t->text[i]))) {
          source_error(l->source, t->start, "invalid binary name");
        }
      }
    }
  } else if (t->kind == LUA_TOKEN_NUMBER) {
    uint64_t bits = read_word(l, 8);
    memcpy(&t->number, &bits, sizeof bits);
  } else if (t->kind > LUA_TOKEN_LABEL ||
             (t->kind < 256 &&
              (!t->kind || !strchr("+-*/%^#<>=(){}[];:,.", t->kind)))) {
    source_error(l->source, t->start, "invalid binary token");
  }
}

char *lua_dump_tokens(Source *source, LuaFunction *fn, size_t *length) {
  Buffer b = {0};
  for (unsigned i = 0; i < 5; i++) {
    put(&b, LUA_DUMP_MAGIC[i]);
  }
  put(&b, fn ? 1 : 0);
  if (fn) {
    /* Recreate lexical bindings, without retaining the captured values. */
    for (LuaUpvalue *u = fn->upvalues; u; u = u->next) {
      dump_kind(&b, LUA_TOKEN_LOCAL);
      dump_name(&b, u->var->name);
      dump_kind(&b, ';');
    }
    dump_kind(&b, LUA_TOKEN_RETURN);
    dump_kind(&b, LUA_TOKEN_FUNCTION);
    dump_kind(&b, '(');
    for (LuaVar *v = fn->params; v; v = v->next) {
      dump_name(&b, v->name);
      if (v->next || fn->vararg) {
        dump_kind(&b, ',');
      }
    }
    if (fn->vararg) {
      dump_kind(&b, LUA_TOKEN_DOTS);
    }
    dump_kind(&b, ')');
  }
  LuaLexer lexer = {.source = source,
                    .at = fn ? fn->body_start : 0,
                    .binary = source->length >= 6 &&
                              !memcmp(source->text, LUA_DUMP_MAGIC, 5)};
  if (!fn) {
    lua_lex_start(&lexer, source);
  } else {
    lua_lex_next(&lexer);
  }
  while (lexer.token.kind != LUA_TOKEN_END && (!fn || lexer.token.start < fn->end)) {
    LuaToken t = lexer.token;
    if (t.kind == LUA_TOKEN_NAME || t.kind == LUA_TOKEN_STRING) {
      dump_text(&b, t.kind, t.text, t.length);
    } else {
      dump_kind(&b, t.kind);
      if (t.kind == LUA_TOKEN_NUMBER) {
        uint64_t bits;
        memcpy(&bits, &t.number, sizeof bits);
        dump_word(&b, bits, 8);
      }
    }
    lua_lex_next(&lexer);
  }
  if (fn) {
    dump_kind(&b, LUA_TOKEN_END_KEYWORD);
  }
  dump_kind(&b, LUA_TOKEN_END);
  *length = b.length;
  return b.data;
}
