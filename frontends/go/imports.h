/* Imports belong to a file. Only the lowered operations are visible to ZX. */
typedef struct GoImport GoImport;

struct GoImport {
  Text alias, path;
  int used;
  GoImport *next;
};

static GoImport *imported(Parser *p, Text alias) {
  for (GoImport *i = p->imports; i; i = i->next) {
    if (same(i->alias, alias)) {
      return i;
    }
  }
  return NULL;
}

static void imports(Parser *p) {
  p->printer = NULL;
  p->printed = 0;
  p->imports = NULL;
  while (take(p, "import")) {
    int group = take(p, "(");
    while (!group || !at(p, ")")) {
      Text alias = letter(*p->tok->text) ? name(p) : NULL;
      Text s = p->tok->text;
      if (*s != '"' && *s != '`') {
        fail(p, "expected import path");
      }
      Text path = source_text(p->src->arena, s + 1, strlen(s) - 2);
      if (!word(path, "fmt strings strconv math sort slices cmp path path/filepath "
                      "errors unicode unicode/utf8 bytes io sync context time log os "
                      "encoding/json encoding/json/v2 io/fs runtime")) {
        fail(p, format(p, "unsupported package %s", path));
      }
      pop(p);
      if (!alias) {
        Text slash = strrchr(path, '/');
        alias = slash ? slash + 1 : path;
      }
      if (imported(p, alias)) {
        fail(p, "duplicate import name");
      }
      for (GoImport *i = p->imports; i; i = i->next) {
        if (same(i->path, path)) {
          fail(p, "duplicate import path");
        }
      }
      GoImport *i = source_alloc(p->src->arena, sizeof *i);
      *i = (GoImport){alias, path, 0, p->imports};
      p->imports = i;
      if (same(path, "fmt")) {
        p->printer = alias;
      }
      if (!group) {
        break;
      }
      if (!at(p, ")")) {
        need(p, ";");
      }
    }
    if (group) {
      need(p, ")");
    }
    need(p, ";");
  }
}

static Text imported_type(Parser *p) {
  GoImport *i = imported(p, p->tok->text);
  if (!i || !same(p->tok->next->text, ".")) {
    return NULL;
  }
  Text member = p->tok->next->next->text;
  if ((same(i->path, "log") && same(member, "Logger")) ||
      (same(i->path, "runtime") &&
       word(member, "Frame Frames Func StackRecord MemProfileRecord BlockProfileRecord "
                    "MemStats Cleanup")) ||
      (word(i->path, "os io/fs") &&
       word(member,
            "FileInfo DirEntry FileMode File Root ProcAttr Process ProcessState")) ||
      (same(i->path, "io") &&
       word(member, "PipeReader PipeWriter Reader Writer ReaderAt WriterAt")) ||
      (same(i->path, "context") &&
       word(member, "Context CancelFunc CancelCauseFunc")) ||
      (same(i->path, "time") &&
       word(member, "Time Duration Location Timer Ticker Month Weekday")) ||
      (same(i->path, "sync") && word(member, "Mutex Cond Locker"))) {
    i->used = 1;
    pop(p);
    pop(p);
    pop(p);
    return "any";
  }
  return NULL;
}

static Text library_call(Parser *p, GoImport *i) {
  pop(p);
  need(p, ".");
  Text member = name(p);
  i->used = 1;
  if (same(i->path, "encoding/json/v2") && same(member, "GetOption")) {
    if (take(p, "[")) {
      need(p, "bool");
      need(p, "]");
    }
    p->libraries |= JSON_OPTIONS;
    return at(p, "(") ? format(p, "$jsonGet(%s)", arguments(p)) : "$jsonGet";
  }
  if (same(i->path, "os")) {
    static const struct {
      Text name;
      int flag;
    } flags[] = {{"O_RDONLY", 0},    {"O_WRONLY", 1},    {"O_RDWR", 2},
                 {"O_CREATE", 64},   {"O_EXCL", 128},    {"O_TRUNC", 512},
                 {"O_APPEND", 1024}, {"O_SYNC", 1052672}};

    for (size_t k = 0; k < sizeof flags / sizeof flags[0]; k++) {
      if (same(flags[k].name, member)) {
        return format(p, "%d", flags[k].flag);
      }
    }
    if (word(member, "ErrExist ErrNotExist ErrPermission ErrDeadlineExceeded")) {
      p->libraries |= OS_FILES;
      p->collections = p->channels = 1;
      return format(p, "$os%s", member);
    }
  }
  if (same(i->path, "os") && word(member, "Stdin Stdout Stderr")) {
    p->libraries |= STDIO;
    p->collections = 1;
    return same(member, "Stdin")    ? "$stdin"
           : same(member, "Stdout") ? "$stdout"
                                    : "$stderr";
  }
  if (same(i->path, "log")) {
    static Text flags[] = {"Ldate",      "Ltime", "Lmicroseconds", "Llongfile",
                           "Lshortfile", "LUTC",  "Lmsgprefix"};
    if (same(member, "LstdFlags")) {
      return "3";
    }
    for (int k = 0; k < 7; k++) {
      if (same(member, flags[k])) {
        return format(p, "%d", 1 << k);
      }
    }
  }
  if (same(i->path, "time")) {
    static const struct {
      Text name, value;
    } constants[] = {{"Nanosecond", "1"},
                     {"Microsecond", "1000"},
                     {"Millisecond", "1000000"},
                     {"Second", "1000000000"},
                     {"Minute", "60000000000"},
                     {"Hour", "3600000000000"},
                     {"RFC3339", "'2006-01-02T15:04:05Z07:00'"},
                     {"RFC3339Nano", "'2006-01-02T15:04:05.999999999Z07:00'"},
                     {"DateOnly", "'2006-01-02'"},
                     {"DateTime", "'2006-01-02 15:04:05'"},
                     {"TimeOnly", "'15:04:05'"}};

    for (size_t k = 0; k < sizeof constants / sizeof constants[0]; k++) {
      if (same(member, constants[k].name)) {
        return constants[k].value;
      }
    }
    static Text months[] = {"January",   "February", "March",    "April",
                            "May",       "June",     "July",     "August",
                            "September", "October",  "November", "December"};
    for (int k = 0; k < 12; k++) {
      if (same(member, months[k])) {
        return format(p, "%d", k + 1);
      }
    }
    if (word(member, "UTC Local")) {
      p->libraries |= CLOCK;
      p->collections = 1;
      p->channels = 1;
      return same(member, "UTC") ? "$utc" : "$local()";
    }
    if (same(member, "Duration")) {
      return format(p, "Math.trunc(%s)", arguments(p));
    }
  }
  if (same(i->path, "context") && same(member, "DeadlineExceeded")) {
    p->libraries |= CONTEXT | CLOCK;
    p->channels = p->collections = 1;
    return "$expired";
  }
  if (same(i->path, "context") && same(member, "Canceled")) {
    p->libraries |= CONTEXT;
    p->channels = 1;
    return "$canceled";
  }
  if (same(i->path, "errors") && same(member, "AsType")) {
    need(p, "[");
    Text target = name(p);
    if (!same(target, "error") && !lookup_type(p, target)) {
      fail(p, "unknown error type");
    }
    need(p, "]");
    p->libraries |= ERRORS;
    return format(p, "$asType(%s,'%s')", arguments(p),
                  same(target, "error") ? "" : target);
  }

  if (same(i->path, "unicode") && word(member, "TurkishCase AzeriCase")) {
    return format(p, "'%s'", member);
  }
  if (same(i->path, "sort") && word(member, "IntSlice Float64Slice StringSlice")) {
    p->libraries |= SEQUENCES;
    p->collections = 1;
    return format(p, "$sortable(%s)", arguments(p));
  }

  Text adapted = adapter_call(p, i->path, member);
  if (adapted) {
    return adapted;
  }
  if (same(i->path, "math")) {
    if (same(member, "Pi")) {
      return "Math.PI";
    }
    if (same(member, "E")) {
      return "Math.E";
    }

    static const struct {
      Text go, zx;
      int arity;
    } functions[] = {
        {"Asin", "asin", 1},   {"Acos", "acos", 1},   {"Atan", "atan", 1},
        {"Cbrt", "cbrt", 1},   {"Expm1", "expm1", 1}, {"Log1p", "log1p", 1},
        {"Abs", "abs", 1},     {"Floor", "floor", 1}, {"Ceil", "ceil", 1},
        {"Trunc", "trunc", 1}, {"Sqrt", "sqrt", 1},   {"Sin", "sin", 1},
        {"Cos", "cos", 1},     {"Tan", "tan", 1},     {"Exp", "exp", 1},
        {"Log", "log", 1},     {"Log2", "log2", 1},   {"Log10", "log10", 1},
        {"Pow", "pow", 2},     {"Min", "min", 2},     {"Max", "max", 2},
        {"Atan2", "atan2", 2}, {"Hypot", "hypot", 2}};

    for (size_t k = 0; k < sizeof functions / sizeof functions[0]; k++) {
      if (same(member, functions[k].go)) {
        need(p, "(");
        Text args = expression(p, 1);
        if (functions[k].arity == 2) {
          need(p, ",");
          args = format(p, "%s,%s", args, expression(p, 1));
        }
        take(p, ",");
        need(p, ")");
        return format(p, "Math.%s(%s)", functions[k].zx, args);
      }
    }
  }
  if (same(i->path, "strconv") && word(member, "Itoa FormatBool")) {
    need(p, "(");
    Text value = expression(p, 1);
    take(p, ",");
    need(p, ")");
    return format(p, "String(%s)", value);
  }
  if (same(i->path, "strings")) {
    static const struct {
      Text go, zx;
      int arity;
    } methods[] = {{"ToUpper", "toUpperCase", 1}, {"ToLower", "toLowerCase", 1},
                   {"TrimSpace", "trim", 1},      {"HasPrefix", "startsWith", 2},
                   {"HasSuffix", "endsWith", 2},  {"Contains", "includes", 2},
                   {"Repeat", "repeat", 2},       {"Split", "split", 2},
                   {"Join", "join", 2},           {"ReplaceAll", "replaceAll", 3}};

    for (size_t k = 0; k < sizeof methods / sizeof methods[0]; k++) {
      if (same(member, methods[k].go)) {
        need(p, "(");
        Text recv = expression(p, 1), args = "";
        for (int n = 1; n < methods[k].arity; n++) {
          need(p, ",");
          Text arg = expression(p, 1);
          args = format(p, "%s%s%s", args, n > 1 ? "," : "", arg);
        }
        take(p, ",");
        need(p, ")");
        if (same(member, "Split")) {
          p->collections = 1;
          return format(p, "$array((%s).split(%s),null,null,'')", recv, args);
        }
        if (same(member, "Join")) {
          p->collections = 1;
          recv = format(p, "$values(%s)", recv);
        }
        return format(p, "(%s).%s(%s)", recv, methods[k].zx, args);
      }
    }
  }
  fail(p, format(p, "unsupported %s.%s", i->path, member));
}
