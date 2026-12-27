/* A composable receives a retained child scope. Evaluate the arguments once,
 * before checking whether the child needs to run, including captured callbacks. */
static Text compose_call(Parser *p, Text n, size_t site, Name *callee) {
  Text slots = callee->slots ? callee->slots : "";
  size_t arity = strlen(slots);
  if (!p->rendering) {
    source_error(p->src, site, "composable call outside composition: %s", n);
  }
  Text args = "", use = "";
  unsigned count = 0;
  if (take(p, "(")) {
    while (!take(p, ")")) {
      Text arg = count < arity && slots[count] == 'c' && at(p, "{") ? lambda_mode(p, 1)
                                                                    : expr(p, 0);
      args = fmt(p, "%s%s%s", args, count ? "," : "", arg);
      use = fmt(p, "%s,$a[%u]", use, count++);
      if (!take(p, ",")) {
        need(p, ")");
        break;
      }
    }
  }
  if (!p->newline && at(p, "{")) {
    /* A trailing lambda binds the last parameter after any omitted defaults. */
    while (count + 1 < arity && slots[count] == 'd') {
      args = fmt(p, "%s%sundefined", args, count ? "," : "");
      use = fmt(p, "%s,$a[%u]", use, count++);
    }
    Text fn = lambda_mode(p, count < arity && slots[count] == 'c');
    args = fmt(p, "%s%s%s", args, count ? "," : "", fn);
    use = fmt(p, "%s,$a[%u]", use, count);
  }
  /* A replacement closure invalidates the group even with identical arguments. */
  if (callee->content) {
    args = fmt(p, "%s%s%s", args, *args ? "," : "", n);
  }
  return fmt(
      p,
      "(($a:any[])=>$group($scope,'%u:%zu',null,$a,($child:any)=>%s($child%s)))([%s])",
      p->file_id, site, n, use, args);
}

#include "lazy_column.h"

static Text compose_builtin(Parser *p, Text n, size_t site) {
  Text imported = lookup(p->type_imports, n);
  if (imported ? !strcmp(imported, "androidx.compose.material3.Scaffold")
               : (p->material_star && !strcmp(n, "Scaffold") && !has(p->results, n))) {
    return scaffold_call(p, site);
  }
  if (lazy_symbol(p, n, "LazyColumn")) {
    return lazy_column(p, site);
  }
  if (p->lazy_builder && !strcmp(n, "item")) {
    return lazy_interval(p, 0);
  }
  if (p->lazy_builder && (!strcmp(n, "items") || lazy_symbol(p, n, "items"))) {
    return lazy_interval(p, 1);
  }
  if (runtime_symbol(p, n, "remember")) {
    if (!p->rendering) {
      source_error(p->src, site, "remember outside composition");
    }
    Text keys = at(p, "(") ? arguments(p) : "";
    Text init = lambda(p);
    return fmt(p, "$remember($scope,'%u:%zu',[%s],%s)", p->file_id, site, keys, init);
  }
  if (runtime_symbol(p, n, "mutableStateOf") ||
      runtime_symbol(p, n, "mutableIntStateOf")) {
    p->compose_used = 1;
    if (take(p, "<")) {
      type(p);
      need(p, ">");
    }
    need(p, "(");
    Text value = expr(p, 0);
    take(p, ",");
    need(p, ")");
    return fmt(p, "new $KState(%s)", value);
  }
  return NULL;
}

/* Reads through Kotlin delegates and .value must observe the currently
 * rendering group. Restore the caller on every return and exceptional exit.
 * Deferred events run outside this stack and never subscribe a stale scope. */
static const char compose_support[] =
    "import {emitLazyColumn as $column,emitScaffold as $scaffold,composeGroup as "
    "$group,remember as $remember,mutableState as $state,"
    "readState as $read,writeState as $write} from 'ziran/ui/composition';\n"
    "let $current:any=null;"
    "class $KState {s:any;constructor(v:any){this.s=$state(v);}"
    "get value():any{return $read($current,this.s);}"
    "set value(v:any){$write(this.s,v);}"
    "getValue(owner:any,prop:any):any{return this.value;}"
    "setValue(owner:any,prop:any,v:any){this.value=v;}}\n";
