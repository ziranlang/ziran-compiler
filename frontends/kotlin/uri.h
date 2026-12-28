#include "java_uri.h"

static Text uri_constructor(Parser *p) {
  Parser look = *p;
  if (!(take(&look, "java") && take(&look, ".") && take(&look, "net") &&
        take(&look, ".") && take(&look, "URI"))) {
    look = *p;
    if (!p->uri_import || !take(&look, p->uri_import)) {
      return NULL;
    }
  }
  if (!at(&look, "(")) {
    return NULL;
  }
  *p = look;
  p->uri = 1;
  return fmt(p, "$newURI(%s)", arguments(p));
}

/* The last expression supplies the block value. Declarations and earlier
 * expressions execute within the exception boundary in lexical order. */
/* A guard that exits a lambda is a statement. Keep its return in the
 * actual lambda body, outside expression wrappers. */
static int return_guard(Parser look) {
  if (!take(&look, "if") || !take(&look, "(")) {
    return 0;
  }
  unsigned depth = 1;
  while (depth && *look.token) {
    if (at(&look, "(")) {
      depth++;
    } else if (at(&look, ")")) {
      depth--;
    }
    next(&look);
  }
  return at(&look, "return");
}

static Text value_statements(Parser *p) {
  Name *saved = p->locals, *getters = p->getters;
  Name *results = p->results, *extensions = p->extensions,
       *reified = p->reified_functions;
  Text body = "";
  Numeric result = NON_NUMERIC;
  while (!at(p, "}")) {
    Parser look = *p;
    result = NON_NUMERIC;
    int named_function = take(&look, "fun") && !at(&look, "(");
    if (return_guard(*p) || at(p, "suspend") || at(p, "return") || named_function ||
        at(p, "@") || at(p, "val") || at(p, "var") || at(p, "throw") ||
        at(p, "while") || at(p, "do") || at(p, "for")) {
      body = fmt(p, "%s%s", body, statement(p));
      take(p, ";");
      continue;
    }
    size_t outer = p->unit_if;
    p->unit_if = p->start + 1;
    Text value = typed_expr(p, 0, &result);
    p->unit_if = outer;
    take(p, ";");
    body = fmt(p, "%s%s%s;", body, at(p, "}") ? "return " : "", value);
    if (at(p, "}")) {
      carry_element(p, value, body);
    }
    if (at(p, "}") && collection_expression(p->list_expressions, value)) {
      collection_result(p, &p->list_expressions, body);
    }
    if (at(p, "}") && map_receiver(p, value)) {
      collection_result(p, &p->map_expressions, body);
    }
  }
  need(p, "}");
  p->lambda_kind = result;
  p->locals = saved;
  p->getters = getters;
  p->results = results;
  p->extensions = extensions;
  p->reified_functions = reified;
  return body;
}

static Text value_block(Parser *p) {
  need(p, "{");
  return value_statements(p);
}

/* A caught class. Exceptions carry their name without its package. */
static Text caught_type(Parser *p) {
  Text t = type(p);
  while (take(p, ".")) {
    t = fmt(p, "%s.%s", t, name(p));
  }
  return *t >= 'a' && *t <= 'z' && strchr(t, '.') ? strrchr(t, '.') + 1 : t;
}

static Text try_value(Parser *p) {
  Text body = value_block(p), handlers = "", cleanup = "";
  while (take(p, "catch")) {
    need(p, "(");
    Text n = name(p);
    need(p, ":");
    Text t = caught_type(p);
    need(p, ")");
    Text test = !strcmp(t, "Throwable") || !strcmp(t, "Exception")
                    ? "true"
                    : fmt(p, "($error.$exception==='%s'||$error.message==='%s')", t, t);
    if (!strcmp(t, "IllegalArgumentException")) {
      test = fmt(p, "(%s||$error.$exception==='NumberFormatException')", test);
    }
    Name *saved = p->locals;
    bind_name(p, &p->locals, n);
    Text handler = value_block(p);
    p->locals = saved;
    handlers = fmt(p, "%sif(%s){const %s=$error;%s}else ", handlers, test, n, handler);
  }
  if (take(p, "finally")) {
    cleanup = fmt(p, "finally%s", block(p));
  }
  if (!*handlers && !*cleanup) {
    source_error(p->src, p->start, "try requires catch or finally");
  }
  return block_call(
      p, fmt(p, "try{%s}%s%s", body,
             *handlers ? fmt(p,
                             "catch($error:any){if($error.$returnTo!==undefined)throw "
                             "$error;%s{throw $error;}}",
                             handlers)
                       : "",
             cleanup));
}

/* A non-local return is a successful exit. A close failure overrides it,
 * while a failing block retains its original exception and suppressed errors. */
static const char use_support[] =
    "function $use(resource:any,block:any):any{let failed:any=null;"
    "try{return "
    "block(resource);}catch(error:any){if(error.$returnTo===undefined)failed=error;"
    "throw error;}"
    "finally{if(resource!==null){if(failed===null){resource.close();}else{"
    "try{resource.close();}catch(closing:any){if(closing!==failed){"
    "if(failed.suppressed===undefined)failed.suppressed=[];failed.suppressed.push("
    "closing);}}}}}}\n";

static Text result_value(Parser *p) {
  Text body = value_block(p);
  p->result = 1;
  if (p->in_suspend && strstr(body, "yield")) {
    return block_call(
        p,
        fmt(p,
            "try{return new $Result(%s,false);}catch(error:any){if(error.$returnTo!=="
            "undefined)throw error;return new $Result(error,true);}",
            block_call(p, body)));
  }
  return fmt(p, "$runCatching(()=>{%s})", body);
}

static const char result_support[] =
    "class $Result{value:any;failed:boolean;constructor(value:any,failed:boolean){"
    "this.value=value;this.failed=failed;}getOrDefault(other:any):any{"
    "return this.failed?other:this.value;}"
    "getOrElse(onFailure:(error:any)=>any):any{"
    "return this.failed?onFailure(this.value):this.value;}getOrNull():any{return "
    "this.failed?null:this.value;}get isFailure(){return this.failed;}get "
    "isSuccess(){return !this.failed;}exceptionOrNull(){return "
    "this.failed?this.value:null;}}"
    "function $runCatching(action:()=>any):$Result{try{return new "
    "$Result(action(),false);}"
    "catch(error:any){if(error.$returnTo!==undefined)throw error;return new "
    "$Result(error,true);}}\n";

static Text string_equals(Parser *p, Text x) {
  need(p, "(");
  Text other = expr(p, 0), ignore = "false";
  if (take(p, ",") && !at(p, ")")) {
    Parser look = *p;
    if (take(&look, "ignoreCase") && take(&look, "=")) {
      *p = look;
    }
    ignore = expr(p, 0);
    take(p, ",");
  }
  need(p, ")");
  p->equality_used = 1;
  return fmt(
      p,
      "(($a:any,$b:any,$fold:boolean)=>$kEquals($a,$b)||($fold&&$a!==null&&$b!==null&&"
      "$a.toLowerCase()===$b.toLowerCase()))(%s,%s,%s)",
      x, other, ignore);
}
