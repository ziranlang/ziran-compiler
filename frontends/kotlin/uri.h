#include "../java/parser.h"

/* Kotlin's synthetic properties use Java accessors, including the distinction
 * between raw and percent-decoded components. Parsing remains in java.net. */
static Text uri_support(Parser *p) {
  Text result = "";
  for (const char *const *part = java_network_sources(); *part; part++) {
    result = fmt(p, "%s%s\n", result, *part);
  }
  return fmt(
      p,
      "%sclass $KotlinURI extends $JavaURI{"
      "constructor(text:string){super(text);}"
      "get rawAuthority():any{return this.getRawAuthority();}"
      "get authority():any{return this.getAuthority();}"
      "get userInfo():any{return this.getUserInfo();}"
      "get rawUserInfo():any{return this.getRawUserInfo();}"
      "get fragment():any{return this.getFragment();}"
      "get rawFragment():any{return this.getRawFragment();}"
      "get rawPath():any{return this.getRawPath();}"
      "get rawQuery():any{return this.getRawQuery();}"
      "parseServerAuthority():$KotlinURI{super.parseServerAuthority();return this;}"
      "}\n"
      "function $newURI(text:string):$KotlinURI{try{return new $KotlinURI(text);}"
      "catch(error:any){if(error.message==='IllegalArgumentException')"
      "throw new Error('URISyntaxException');throw error;}}\n",
      result);
}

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
  while (!at(p, "}")) {
    Parser look = *p;
    int named_function = take(&look, "fun") && !at(&look, "(");
    if (return_guard(*p) || at(p, "suspend") || at(p, "return") || named_function ||
        at(p, "@") || at(p, "val") || at(p, "var") || at(p, "throw") ||
        at(p, "while") || at(p, "for")) {
      body = fmt(p, "%s%s", body, statement(p));
      take(p, ";");
      continue;
    }
    size_t outer = p->unit_if;
    p->unit_if = p->start + 1;
    Text value = expr(p, 0);
    p->unit_if = outer;
    take(p, ";");
    body = fmt(p, "%s%s%s;", body, at(p, "}") ? "return " : "", value);
  }
  need(p, "}");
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

static Text try_value(Parser *p) {
  Text body = value_block(p), handlers = "", cleanup = "";
  while (take(p, "catch")) {
    need(p, "(");
    Text n = name(p);
    need(p, ":");
    Text t = type(p);
    while (take(p, ".")) {
      t = fmt(p, "%s.%s", t, name(p));
    }
    need(p, ")");
    Text test = !strcmp(t, "Throwable") || !strcmp(t, "Exception")
                    ? "true"
                    : fmt(p, "($error.$exception==='%s'||$error.message==='%s')", t, t);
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
  return fmt(p, "$runCatching(()=>{%s})", body);
}

static const char result_support[] =
    "class $Result{value:any;failed:boolean;constructor(value:any,failed:boolean){"
    "this.value=value;this.failed=failed;}getOrDefault(other:any):any{"
    "return this.failed?other:this.value;}}"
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
  return fmt(p,
             "(($a:any,$b:any,$fold:boolean)=>$a===$b||($fold&&$a!==null&&$b!==null&&"
             "$a.toLowerCase()===$b.toLowerCase()))(%s,%s,%s)",
             x, other, ignore);
}
