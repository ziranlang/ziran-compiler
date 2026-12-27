/* A composable receives a retained child scope. Evaluate the arguments once,
 * before checking whether the child needs to run, including captured callbacks. */
static int content_mode(char slot) {
  return slot == 'C' ? 2 : slot == 'R' ? 3 : slot == 'c';
}

static int layout_symbol(Parser *p, Text n, Text symbol) {
  Text path = lookup(p->type_imports, n);
  const char prefix[] = "androidx.compose.foundation.layout.";
  if (path) {
    return !strncmp(path, prefix, sizeof prefix - 1) &&
           !strcmp(path + sizeof prefix - 1, symbol);
  }
  return p->layout_star && !strcmp(n, symbol) && !has(p->results, n);
}

static Text compose_call(Parser *p, Text n, size_t site, Name *callee) {
  Text slots = callee->slots ? callee->slots : "";
  size_t arity = strlen(slots);
  if (!p->rendering && !p->collecting) {
    source_error(p->src, site, "composable call outside composition: %s", n);
  }
  Text args = "", use = "";
  unsigned count = 0;
  if (take(p, "(")) {
    while (!take(p, ")")) {
      Text arg = count < arity && content_mode(slots[count]) && at(p, "{")
                     ? lambda_mode(p, content_mode(slots[count]))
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
    Text fn = named_lambda(p, count < arity ? content_mode(slots[count]) : 0, n);
    args = fmt(p, "%s%s%s", args, count ? "," : "", fn);
    use = fmt(p, "%s,$a[%u]", use, count);
  }
  /* A replacement closure invalidates the group even with identical arguments. */
  if (callee->content > 1) {
    if (callee->content != p->layout_receiver) {
      source_error(p->src, site, "missing matching layout receiver");
    }
    use = fmt(p, ",$layout%s", use);
  }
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
  if (p->activity_receiver &&
      (imported
           ? !strcmp(imported, "androidx.activity.compose.setContent")
           : (p->activity_star && !strcmp(n, "setContent") && !has(p->results, n)))) {
    p->compose_used = 1;
    if (take(p, "(")) {
      need(p, ")");
    }
    Text content = named_lambda(p, 1, n);
    return fmt(p, "this.setContent(%s)", content);
  }
  if (imported
          ? !strcmp(imported, "androidx.compose.material3.AlertDialog")
          : (p->material_star && !strcmp(n, "AlertDialog") && !has(p->results, n))) {
    if (!p->rendering && !p->collecting) {
      source_error(p->src, site, "composable call outside composition: AlertDialog");
    }
    p->compose_used = p->dialog_used = 1;
    /* Modifier occupies the third position. Dismissal is an event, whereas
     * the buttons, icon, title and body are independently composed slots. */
    const char *names[] = {"onDismissRequest",
                           "confirmButton",
                           "",
                           "dismissButton",
                           "icon",
                           "title",
                           "text"};
    Text args = slot_args(p, names, 7, 0, 0x7a, 0, 3);
    return fmt(p, "$dialog($scope,'%u:%zu',{%s})", p->file_id, site, args);
  }
  if (imported ? !strcmp(imported, "androidx.compose.material3.Scaffold")
               : (p->material_star && !strcmp(n, "Scaffold") && !has(p->results, n))) {
    return scaffold_call(p, site);
  }
  if (layout_symbol(p, n, "Column") || layout_symbol(p, n, "Row")) {
    p->compose_used = 1;
    if (!p->rendering && !p->collecting) {
      source_error(p->src, site, "layout outside composition");
    }
    int column = layout_symbol(p, n, "Column"), mode = column ? 2 : 3;
    const char *names[] = {
        "modifier", column ? "verticalArrangement" : "horizontalArrangement",
        column ? "horizontalAlignment" : "verticalAlignment", "content"};
    Text args = lazy_args(p, names, 4, 0, 8, mode);
    if (at(p, "{") && !p->newline) {
      args = fmt(p, "%scontent:%s", args, named_lambda(p, mode, n));
    }
    return fmt(p, "$linear($scope,'%u:%zu','%s',{%s})", p->file_id, site,
               column ? "column" : "row", args);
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
  if (imported ? !strcmp(imported, "androidx.compose.runtime.saveable.rememberSaveable")
               : (p->saveable_star && !strcmp(n, "rememberSaveable") &&
                  !has(p->results, n))) {
    p->compose_used = 1;
    if (!p->rendering && !p->collecting) {
      source_error(p->src, site, "rememberSaveable outside composition");
    }
    Text keys = at(p, "(") ? arguments(p) : "";
    Parser init = *p;
    need(&init, "{");
    if (!runtime_symbol(&init, init.token, "mutableStateOf") &&
        !runtime_symbol(&init, init.token, "mutableIntStateOf") &&
        !runtime_symbol(&init, init.token, "mutableLongStateOf")) {
      source_error(p->src, site, "expected mutable state in rememberSaveable");
    }
    return fmt(p, "$saveState($scope,'%u:%zu',[%s],%s)", p->file_id, site, keys,
               lambda(p));
  }
  if (runtime_symbol(p, n, "remember")) {
    p->compose_used = 1;
    if (!p->rendering && !p->collecting) {
      source_error(p->src, site, "remember outside composition");
    }
    Text keys = at(p, "(") ? arguments(p) : "";
    Text init = lambda(p);
    return fmt(p, "$remember($scope,'%u:%zu',[%s],%s)", p->file_id, site, keys, init);
  }
  if (runtime_symbol(p, n, "mutableStateOf") ||
      runtime_symbol(p, n, "mutableIntStateOf") ||
      runtime_symbol(p, n, "mutableLongStateOf")) {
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
    "$group,emitLinear as $linear,remember as $remember,rememberSaveableState as "
    "$saveCell,mutableState as $state,"
    "readState as $read,writeState as $write} from 'ziran/ui/composition';\n"
    "let $current:any=null;"
    "class $KState "
    "{s:any;constructor(v:any,cell?:any){this.s=cell===undefined?$state(v):cell;}"
    "get value():any{return $read($current,this.s);}"
    "set value(v:any){$write(this.s,v);}"
    "getValue(owner:any,prop:any):any{return this.value;}"
    "setValue(owner:any,prop:any,v:any){this.value=v;}}\n"
    "function $saveState(scope:any,site:string,keys:any[],init:any){"
    "const cell=$saveCell(scope,site,keys,()=>init().s);"
    "return $remember(scope,site+':delegate',[cell],()=>new $KState(null,cell));}\n";
