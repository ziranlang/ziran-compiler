/* The Python files of a program. The entry reads the files that it imports, and all
 * of them become one source with one set of support functions. The body of a file runs
 * when the first import statement for it does. */
#ifndef PYTHON_PROGRAM_MODULES_H
#define PYTHON_PROGRAM_MODULES_H

typedef struct PyModule {
  const char *name; /* As the program imports it: pkg.part. */
  const char *path;
  Source *source;
  Tree *body;
  Tree *closures; /* Cell and free names indexed by function offset. */
  ScopePy scope;
  struct AsyncName *async_names;
  int package, declared, declaring;
  int library; /* From the standard library, not of the program. */
  unsigned id;
  struct PyModule *next;
} PyModule;

static const char *join(Python *p, const char *a, const char *b, const char *c) {
  size_t size = strlen(a) + strlen(b) + strlen(c) + 1;
  char *result = source_alloc(p->arena, size);
  snprintf(result, size, "%s%s%s", a, b, c);
  return result;
}

/* A module that isn't a file of the program. */
static int library_name(const char *module) {
  return library_exports(module) || stdlib_module(module) || tk_module(module) ||
         !strncmp(module, "ziran.", 6) || !strncmp(module, "ziran/", 6) ||
         listed(" __future__ builtins math json string contextlib asyncio os "
                "importlib ",
                module);
}

/* The name of the package that a module belongs to: a package belongs to itself. */
static const char *package_name(Python *p, const PyModule *m) {
  const char *dot = strrchr(m->name, '.');
  return m->package || !dot ? (m->package ? m->name : "")
                            : source_text(p->arena, m->name, (size_t)(dot - m->name));
}

/* The full name of the module that an import statement names, from the dots before it.
 */
static const char *imported_name(Python *p, Tree *n, const char *module) {
  int level = is(n, "ImportFrom") ? atoi(text(n, "level")) : 0;
  if (!level || !p->module) {
    return module;
  }
  const char *package = package_name(p, p->module);
  while (--level) {
    const char *dot = strrchr(package, '.');
    if (!dot) {
      source_error(p->source, n->offset,
                   "Python: attempted relative import beyond top-level package");
    }
    package = source_text(p->arena, package, (size_t)(dot - package));
  }
  return !*package ? module : !*module ? package : join(p, package, ".", module);
}

static PyModule *find_module(Python *p, const char *name) {
  PyModule *m = p->modules;
  while (m && strcmp(m->name, name)) {
    m = m->next;
  }
  return m;
}

static PyModule *enter_module(Python *p, PyModule *m) {
  PyModule *before = p->module;
  if (before) {
    before->async_names = p->async_names;
  }
  p->module = m;
  p->source = m->source;
  p->scope = &m->scope;
  p->async_names = m->async_names;
  return before;
}

static void read_imports(Python *p, Tree *n);

/* The file of a module in DIRECTORY, or NULL. A folder without __init__.py is a package
 * too, which has no file. */
static const char *module_file(Python *p, const char *directory, const char *name,
                               int *package) {
  static const char *const forms[] = {".py", "/__init__.py", ""};
  for (*package = 0; *package < 3; ++*package) {
    HostFileInfo info;
    const char *path = join(p, directory, module_path(p, name), forms[*package]);
    if (!host_stat(path, 1, &info) &&
        info.kind == (*package < 2 ? HOST_FILE : HOST_DIRECTORY)) {
      return path;
    }
  }
  return NULL;
}

/* Saved scripts depend on imported sources and any text included with them. */
static char *python_input(Python *p, const char *path, size_t *length) {
  char *data = frontend_read_source(p->frontend, path, length);
  if (p->frontend->include_inputs) {
    SourceOverlay *input = source_alloc(p->arena, sizeof *input);
    input->path = path;
    input->text = data;
    input->length = *length;
    input->next = *p->frontend->include_inputs;
    *p->frontend->include_inputs = input;
  }
  return data;
}

/* Reads the file of a module once. Some modules of the standard library are Python
 * files as well, which the program's own files come before. */
static PyModule *read_module(Python *p, const char *name) {
  PyModule *m = find_module(p, name);
  if (m || library_name(name) || !p->directory) {
    return m;
  }
  int package, library = 0;
  /* CPython imports the frozen site helpers before searching the script directory. */
  const char *path = listed(" site _sitebuiltins ", name)
                         ? NULL
                         : module_file(p, p->directory, name, &package);
  if (!path) {
    const char *root =
        p->compiler_root && *p->compiler_root ? p->compiler_root : getenv("ZIRAN_ROOT");
    path = root ? module_file(p, join(p, root, "/modules/python/library/", ""), name,
                              &package)
                : NULL;
    if (!path || package == 2) {
      return NULL;
    }
    library = 1;
  }
  m = source_alloc(p->arena, sizeof *m);
  *m = (PyModule){.name = name,
                  .path = path,
                  .package = package,
                  .library = library,
                  .id = ++p->serial};
  PyModule **end = &p->modules;
  while (*end) {
    end = &(*end)->next;
  }
  *end = m;
  char prefix[32];
  snprintf(prefix, sizeof prefix, "$m%u_", m->id);
  m->scope.prefix = join(p, prefix, "", "");
  m->source = source_alloc(p->arena, sizeof *m->source);
  *m->source = (Source){path, "", 0, p->arena};
  if (package < 2) {
    m->source->text = python_input(p, path, &m->source->length);
    PyModule *before = enter_module(p, m);
    m->body = field(parse_tree(p), "body");
    read_imports(p, m->body);
    enter_module(p, before);
  }
  return m;
}

/* The support functions supply these module objects directly. Static and
 * literal dynamic imports must resolve to the same object. */
static const struct {
  const char *name, *object;
} intrinsic_modules[] = {{"builtins", "$builtins"},
                         {"sys", "$lib_sys"},
                         {"math", "$math"},
                         {"shutil", "$shutilModule()"},
                         {"xml", "$lib_xml"},
                         {"json", "$lib_json"},
                         {"string", "$lib_string"},
                         {"contextlib", "$lib_contextlib"},
                         {"importlib", "$lib_importlib"}};

/* xml is supplied by the intrinsic library. Its SAX child and descendants
 * are ordinary Python files and keep their public dotted names. */
static int xml_sax_module(const char *name) {
  return !strcmp(name, "xml.sax") || !strncmp(name, "xml.sax.", 8);
}

/* Reads a module after the packages around it. */
static PyModule *read_dotted(Python *p, const char *name) {
  if (library_name(name)) {
    /* Constructors and methods issuing runtime deprecations use the same
     * filters, registry and handlers as an explicit import of warnings. */
    if (listed(" _warnings array collections collections.abc _collections_abc datetime "
               "_datetime _pydatetime pathlib tarfile typing wave xmlrpc "
               "xmlrpc.client ",
               name)) {
      read_module(p, "warnings");
    }
    if (!strcmp(name, "shutil")) {
      PyModule *archive = read_module(p, "_shutil_archive");
      if (p->directory && (!archive || !archive->library)) {
        source_error(p->source, 0, "Python: cannot load shutil archive support");
      }
    }
    if (listed(" xmlrpc xmlrpc.client ", name)) {
      read_dotted(p, "http");
      read_dotted(p, "urllib.parse");
      PyModule *transport = read_module(p, "_xmlrpc_transport");
      if (p->directory && (!transport || !transport->library)) {
        source_error(p->source, 0, "Python: cannot load XML-RPC transport support");
      }
    }
    if (!strcmp(name, "builtins")) {
      p->uses_builtins = 1;
    }
    for (size_t i = 0; i < sizeof intrinsic_modules / sizeof *intrinsic_modules; i++) {
      if (!strcmp(name, intrinsic_modules[i].name)) {
        p->intrinsic_modules |= 1u << i;
        break;
      }
    }
    return NULL;
  }
  PyModule *m;
  int sax = xml_sax_module(name);
  if (sax) {
    read_dotted(p, "xml");
  }
  const char *end = sax ? name + 3 : name - 1;
  do {
    end = strchr(end + 1, '.');
    m = read_module(
        p, source_text(p->arena, name, end ? (size_t)(end - name) : strlen(name)));
  } while (m && end);
  return m;
}

/* A block that only type checkers read, or that never runs. */
static int never_runs(Tree *test) {
  Tree *value = field(test, "value");
  return (is(test, "Name") && !strcmp(text(test, "id"), "TYPE_CHECKING")) ||
         (is(test, "Attribute") && !strcmp(text(test, "attr"), "TYPE_CHECKING")) ||
         (is(test, "Constant") && value &&
          (!strcmp(value->text, "false") || !strcmp(value->text, "0")));
}

static int module_uses(Python *p, Tree *n, Tree *parent, Tree *outer, Tree *import,
                       const char *root, const char *part, Binding **members, int mark);

/* Only the datetime class exposes utcnow and utcfromtimestamp. Reuse the
 * projection proof for direct module reads. Any escape, dynamic import or
 * unknown member keeps the complete warning machinery. */
static int plain_datetime(Python *p, Tree *statement, Tree *alias) {
  if (p->module != p->modules || p->module->body != statement ||
      more(field(statement, "names")) || !is(statement, "Import") ||
      !listed(" datetime _datetime _pydatetime ", text(alias, "name"))) {
    return 0;
  }
  const char *root =
      field(alias, "asname") ? text(alias, "asname") : text(alias, "name");
  Binding *members = NULL;
  if (!module_uses(p, statement, NULL, NULL, statement, root, NULL, &members, 0)) {
    return 0;
  }
  for (Binding *b = members; b; b = b->next) {
    if (!listed(" date time timedelta timezone tzinfo MINYEAR MAXYEAR UTC ", b->name)) {
      return 0;
    }
  }
  return 1;
}

/* A sole, statically read parser import can project the C exports directly.
 * Keep the package for local modules, aliases that escape, or sibling imports. */
static int direct_parser(Python *p, Tree *statement, Tree *alias) {
  if (p->module != p->modules || p->module->body != statement ||
      !is(statement, "Import") || more(field(statement, "names")) ||
      strcmp(text(alias, "name"), "urllib.parse")) {
    return 0;
  }
  int package;
  if (module_file(p, p->directory, "urllib", &package)) {
    return 0;
  }
  int named = field(alias, "asname") != NULL;
  const char *root = named ? text(alias, "asname") : "urllib";
  Binding *members = NULL;
  return module_uses(p, statement, NULL, NULL, statement, root, named ? NULL : "parse",
                     &members, 0) &&
         members;
}

#include "site_builtins.h"

static void read_imports(Python *p, Tree *n) {
  for (; n; n = n->next) {
    if (is(n, "If") && never_runs(field(n, "test"))) {
      read_imports(p, field(n, "orelse"));
      continue;
    }
    if (is(n, "Name") && is(field(n, "ctx"), "Load")) {
      p->site_builtins |= site_builtin(text(n, "id"));
    }
    if (is(n, "Import") || is(n, "ImportFrom")) {
      const char *from = is(n, "ImportFrom") ? text(n, "module") : NULL;
      for (Tree *a = field(n, "names"); a; a = more(a)) {
        const char *name = from ? imported_name(p, n, from) : text(a, "name");
        if (!strcmp(name, "builtins")) {
          const char *member = from ? text(a, "name") : "*";
          p->site_builtins |= !strcmp(member, "*") ? SITE_ALL : site_builtin(member);
        }
        if (plain_datetime(p, n, a) || direct_parser(p, n, a)) {
          continue;
        }
        PyModule *m = *name ? read_dotted(p, name) : NULL;
        if (from && !strcmp(name, "xml") && !strcmp(text(a, "name"), "sax")) {
          read_dotted(p, "xml.sax");
        }
        if (from && strcmp(text(a, "name"), "*") && ((m && m->package) || !*name)) {
          read_module(p, *name ? join(p, name, ".", text(a, "name")) : text(a, "name"));
        }
      }
    } else if (is(n, "Call") && !more(field(n, "args"))) {
      /* importlib.import_module('name') and __import__('name') */
      Tree *fn = field(n, "func"), *arg = field(field(n, "args"), "value");
      const char *name = is(fn, "Name") ? text(fn, "id") : text(fn, "attr");
      if (listed(" import_module __import__ ", name) && is(arg, "str") &&
          strlen(arg->text) > 2 && arg->text[1] != '.') {
        const char *module =
            source_text(p->arena, arg->text + 1, strlen(arg->text) - 2);
        if (!strcmp(module, "builtins")) {
          p->site_builtins = SITE_ALL;
        }
        read_dotted(p, module);
      }
    }
    /* sys.modules already contains builtins before the program starts. */
    if ((is(n, "Attribute") && !strcmp(text(n, "attr"), "modules")) ||
        (is(n, "alias") && !strcmp(text(n, "name"), "modules"))) {
      read_dotted(p, "builtins");
      p->site_builtins = SITE_ALL;
    }
    /* What looks for modules by name needs a table of them. */
    p->finds_modules |=
        (is(n, "Name") && !strcmp(text(n, "id"), "__import__")) ||
        (is(n, "Attribute") && !strcmp(text(n, "attr"), "modules")) ||
        (is(n, "alias") && listed(" importlib modules ", text(n, "name"))) ||
        (is(n, "ImportFrom") && !strcmp(text(n, "module"), "importlib"));
    read_imports(p, n->child);
  }
}

static void declare_module(Python *p, PyModule *m);

/* The names that `from module import *` takes: those of __all__, or else all that don't
 * start with an underscore. */
static Binding *star_names(Python *p, PyModule *m) {
  Binding *names = NULL;
  for (Tree *n = m->body; n; n = more(n)) {
    Tree *value = field(n, "value");
    if (is(n, "Assign") && is(field(n, "targets"), "Name") &&
        !strcmp(text(field(n, "targets"), "id"), "__all__") &&
        (is(value, "List") || is(value, "Tuple"))) {
      for (Tree *item = field(value, "elts"); item; item = more(item)) {
        if (is(field(item, "value"), "str")) {
          const char *quoted = field(item, "value")->text;
          Binding *b = source_alloc(p->arena, sizeof *b);
          b->name = source_text(p->arena, quoted + 1, strlen(quoted) - 2);
          b->next = names;
          names = b;
        }
      }
      return names;
    }
  }
  declare_module(p, m);
  for (Binding *b = m->scope.bindings; b; b = b->next) {
    if (*b->name != '_') {
      Binding *own = source_alloc(p->arena, sizeof *own);
      own->name = b->name;
      own->next = names;
      names = own;
    }
  }
  return names;
}

static PyModule *star_module(Python *p, Tree *n) {
  return is(n, "ImportFrom") && !strcmp(text(field(n, "names"), "name"), "*")
             ? find_module(p, imported_name(p, n, text(n, "module")))
             : NULL;
}

/* Runs the modules of a dotted name from the first one on. */
static PyModule *run_modules(Python *p, Tree *n, const char *name) {
  PyModule *m = NULL;
  const char *end;
  size_t length = xml_sax_module(name) ? 4 : 0;
  do {
    end = strchr(name + length, '.');
    length = end ? (size_t)(end - name) : strlen(name);
    const char *part = source_text(p->arena, name, length);
    PyModule *next = find_module(p, part);
    if (!next) {
      if (p->nesting < 2) {
        source_error(p->source, n->offset, "Python: no module named '%s'", part);
      }
      emit(p, "$missingModule('%s'%s%s%s);", part, m && !m->package ? ",'" : "",
           m && !m->package ? m->name : "", m && !m->package ? "'" : "");
      return NULL;
    }
    if (m) {
      const char *dot = strrchr(part, '.');
      emit(p, "$submodule($module%u,'%s',$module%u);", m->id, dot ? dot + 1 : part,
           next->id);
    } else if (!strcmp(part, "xml.sax")) {
      emit(p, "$submodule($lib_xml,'sax',$module%u);", next->id);
    } else {
      emit(p, "$import($module%u);", next->id);
    }
    m = next;
    length++;
  } while (end);
  return m;
}

/* An import of files of the program, or of a module that doesn't exist. */
static void import_program(Python *p, Tree *n, Tree *a) {
  if (a) {
    const char *name = text(a, "name");
    PyModule *m = run_modules(p, n, name);
    if (m && field(a, "asname")) {
      emit(p, "%s=$module%u;", slot(p, text(a, "asname")), m->id);
    } else if (m && xml_sax_module(name)) {
      emit(p, "%s=$lib_xml;", slot(p, "xml"));
    } else if (m) {
      const char *first = source_text(p->arena, name, strcspn(name, "."));
      emit(p, "%s=$module%u;", slot(p, first), find_module(p, first)->id);
    }
    return;
  }
  const char *name = imported_name(p, n, text(n, "module"));
  PyModule *m = *name ? run_modules(p, n, name) : NULL;
  if (*name && !m) {
    return;
  }
  if (star_module(p, n)) {
    for (Binding *b = star_names(p, m); b; b = b->next) {
      emit(p, "%s=$from($module%u,'%s');", slot(p, b->name), m->id, b->name);
    }
    return;
  }
  for (Tree *a = field(n, "names"); a; a = more(a)) {
    const char *member = text(a, "name");
    PyModule *child = find_module(p, *name ? join(p, name, ".", member) : member);
    const char *to = slot(p, field(a, "asname") ? text(a, "asname") : member);
    if (!m && !child) {
      source_error(p->source, n->offset, "Python: no module named '%s'", member);
    } else if (!m) {
      emit(p, "%s=$import($module%u);", to, child->id);
    } else if (child) {
      emit(p, "%s=$from($module%u,'%s',$module%u);", to, m->id, member, child->id);
    } else {
      emit(p, "%s=$from($module%u,'%s');", to, m->id, member);
    }
  }
}

/* Whether the import N is for files of the program. */
static int program_import(Python *p, Tree *n, const char *module) {
  if (!p->directory) {
    return 0;
  }
  const char *name = imported_name(p, n, module);
  if (!*name) {
    return 1;
  }
  size_t first = strcspn(name, ".");
  if (find_module(p, source_text(p->arena, name, first))) {
    return 1;
  }
  return strcmp(name, "urllib.parse") && !library_name(name) &&
         strcmp(local_module_suffix(p, module_path(p, name)), ".c");
}

/* The object that stands for a module. Its members are the variables themselves. */
static void module_object(Python *p, PyModule *m) {
  const char *before = variables(&m->scope);
  emit(p, "const $module%u=$makeModule('%s',{", m->id, *m->name ? m->name : "__main__");
  /* The bindings are kept in reverse order. */
  size_t count = 0;
  for (Binding *b = m->scope.bindings; b; b = b->next) {
    count++;
  }
  const char **names = source_alloc(p->arena, (count + 1) * sizeof *names);
  for (Binding *b = m->scope.bindings; b; b = b->next) {
    names[--count] = b->name;
  }
  for (; *names; names++) {
    emit(p, "get %s(){return %s%s;},set %s($value){%s%s=$value;},", *names, before,
         *names, *names, before, *names);
  }
  emit(p, "}");
}

static void declare_module(Python *p, PyModule *m) {
  if (m->declared || m->declaring) {
    return;
  }
  m->declaring = 1;
  PyModule *before = enter_module(p, m);
  async_functions(p, m->body, 0);
  declarations(p, m->body);
  enter_module(p, before);
  m->declared = 1;
}

static void define_module(Python *p, PyModule *m) {
  PyModule *before = enter_module(p, m);
  module_object(p, m);
  if (m->body) {
    emit(p, ",function(){");
    if (lookup(&m->scope, "__annotations__")) {
      emit(p, "%s__annotations__=new Map();\n", m->scope.prefix);
    }
    block(p, m->body);
    emit(p, "}");
  }
  emit(p, ");\n");
  enter_module(p, before);
}

/* Finds a module by its name, for importlib. */
static void module_table(Python *p) {
  emit(p,
       "function $programModule(name){switch(name){case '__main__':return $module0;");
  for (PyModule *m = p->modules->next; m; m = m->next) {
    emit(p, "case '%s':return $module%u;", m->name, m->id);
  }
  size_t count = sizeof intrinsic_modules / sizeof *intrinsic_modules;
  for (size_t i = 0; i < count; i++) {
    if (p->intrinsic_modules & (1u << i)) {
      emit(p, "case '%s':return %s;", intrinsic_modules[i].name,
           intrinsic_modules[i].object);
    }
  }
  emit(p, "}}\nfunction $programNames(){return ['__main__'");
  for (PyModule *m = p->modules->next; m; m = m->next) {
    emit(p, ",'%s'", m->name);
  }
  for (size_t i = 0; i < count; i++) {
    if (p->intrinsic_modules & (1u << i)) {
      emit(p, ",'%s'", intrinsic_modules[i].name);
    }
  }
  emit(p, "];}\n");
}

#endif
