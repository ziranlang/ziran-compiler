/* Resolve package operations at compile time. Inline each adapter once per
 * image and share its dependencies across all source files in the package. */
enum {
  ORDER = 1,
  SEQUENCES = 2,
  PATHS = 4,
  ERRORS = 8,
  PRINTING = 16,
  TEXT = 32,
  UTF = 64,
  BYTES = 128,
  MATH = 256,
  STREAMS = 1024 | BYTES | ERRORS,
  PIPE = 2048,
  CONVERT = 4096 | BYTES | ERRORS,
  SPECIAL = 16384,
  FLOAT_TEXT = 8192 | CONVERT | SPECIAL,
  FLOAT_FORMAT = 1073741824 | FLOAT_TEXT,
  SYNC = 32768 | PIPE,
  CONTEXT = 65536 | PIPE | ERRORS,
  STDIO = 262144 | STREAMS | PRINTING,
  SCAN = 524288 | STDIO | FLOAT_TEXT,
  CLOCK = 131072 | PIPE | BYTES | ERRORS,
  LOGGING = 1048576 | STDIO | CLOCK,
  OS_INFO = 8388608 | STREAMS | PATHS,
  RUNTIME = 33554432 | OS_INFO | PIPE,
  PROFILING = 67108864 | RUNTIME | CLOCK,
  TRACING = 134217728 | RUNTIME | CLOCK,
  FINALIZERS = 268435456 | RUNTIME,
  POINTERS = 536870912,
  OS_FILES = 16777216 | OS_INFO | CLOCK,
  JSON_IO = 4194304 | STREAMS,
  JSON_OPTIONS = 2097152,
  RUNES = 512 | BYTES | SEQUENCES
};

typedef struct {
  Text packages, member;
  int arity;
  unsigned uses;
  Text body;
} LibraryFunction;

#include "paths.h"
#include "coordination.h"
#include "clock_helpers.h"
#include "stdio_helpers.h"
#include "log_helpers.h"
#include "json_helpers.h"
#include "os_helpers.h"
#include "file_helpers.h"
#include "profile_helpers.h"
#include "trace_helpers.h"
#include "runtime_helpers.h"
#include "convert_helpers.h"
#include "float_text.h"
#include "stream_helpers.h"
#include "text_helpers.h"
#include "rune_helpers.h"
#include "sequence_helpers.h"
static const LibraryFunction library[] = {
    {"sync", "OnceFunc", 1, SYNC, "return $once(a);"},
    {"sync", "OnceValue", 1, SYNC, "return $once(a);"},
    {"sync", "OnceValues", 1, SYNC, "return $once(a);"},
    {"sync", "NewCond", 1, SYNC, "return $condition(a.get?a.get():a);"},
    {"context", "Background", 0, CONTEXT, "return $background;"},
    {"context", "TODO", 0, CONTEXT, "return $todo;"},
    {"context", "WithValue", 3, CONTEXT, "return $context(a,false,false,b,c);"},
    {"context", "WithoutCancel", 1, CONTEXT,
     "return $context(a,false,true,null,null);"},
    {"context", "WithCancel", 1, CONTEXT,
     "const ctx=$context(a,true,false,null,null);return "
     "[ctx,()=>ctx.cancel($canceled,$canceled)];"},
    {"context", "WithCancelCause", 1, CONTEXT,
     "const ctx=$context(a,true,false,null,null);return "
     "[ctx,(e:any)=>ctx.cancel($canceled,e.nilFlag?$canceled:e)];"},
    {"context", "Cause", 1, CONTEXT, "return a.state.cause;"},
    {"context", "AfterFunc", 2, CONTEXT, "return $onCancel(a,b);"},
#include "stream_calls.h"
#include "convert_calls.h"
#include "special_calls.h"
#include "clock_calls.h"
#include "stdio_calls.h"
#include "log_calls.h"
#include "json_calls.h"
#include "os_calls.h"
#include "runtime_calls.h"
#include "text_calls.h"
#include "rune_calls.h"
#include "sequence_calls.h"
    {"cmp", "Compare", 2, ORDER, "return $compare(a,b);"},
    {"cmp", "Less", 2, ORDER, "return $compare(a,b)<0;"},
    {"cmp", "Or", -1, ORDER,
     "for(let i=0;i<a.length;i++)if(a[i]!==0&&a[i]!==''&&a[i]!==false)return "
     "a[i];return a[0];"},
    {"slices", "Equal", 2, SEQUENCES, "return $seqCompare(a,b,true)===0;"},
    {"slices", "Compare", 2, SEQUENCES, "return $seqCompare(a,b,false);"},
    {"slices", "Contains", 2, SEQUENCES, "return $values(a).indexOf(b)>=0;"},
    {"slices", "Index", 2, SEQUENCES, "return $values(a).indexOf(b);"},
    {"slices bytes", "Clone", 1, SEQUENCES,
     "return a.nilFlag?a:$array($values(a),null,null,a.zero);"},
    {"slices", "Clip", 1, SEQUENCES,
     "return a.nilFlag?a:$part(a,0,a.length,a.length);"},
    {"slices", "Max", 1, SEQUENCES, "return $extreme(a,1);"},
    {"slices", "Min", 1, SEQUENCES, "return $extreme(a,-1);"},
    {"slices", "Reverse", 1, SEQUENCES,
     "for(let i=0;i<Math.floor(a.length/2);i++){const j=a.length-i-1;const "
     "v=$read(a,i);$store(a,i,$read(a,j));$store(a,j,v);}"},
    {"slices", "Compact", 1, SEQUENCES,
     "if(a.length===0)return a;let n=1;for(let i=1;i<a.length;i++){const "
     "v=$read(a,i);if(v!==$read(a,n-1)){$store(a,n,v);n++;}}return $shorten(a,n);"},
    {"slices", "Delete", 3, SEQUENCES,
     "if(b<0||c<b||c>a.length)throw 'slice bounds';for(let "
     "i=c;i<a.length;i++)$store(a,i-c+b,$read(a,i));return $shorten(a,a.length-c+b);"},
    {"slices", "Concat", -1, SEQUENCES,
     "const out:any[]=[];for(let i=0;i<a.length;i++)for(let "
     "j=0;j<a[i].length;j++)out.push($read(a[i],j));const "
     "s=$array(out,null,null,a[0].zero);return out.length?s:$nil(s);"},
    {"slices bytes", "Repeat", 2, SEQUENCES,
     "if(b<0)throw 'negative repeat';const out:any[]=[];for(let i=0;i<b;i++)for(let "
     "j=0;j<a.length;j++)out.push($read(a,j));return $array(out,null,null,a.zero);"},
    {"slices", "BinarySearch", 2, SEQUENCES,
     "const i=$search(a,b);return [i,i<a.length&&$compare($read(a,i),b)===0];"},
    {"slices", "Sort", 1, SEQUENCES, "$sort(a);"},
    {"slices", "IsSorted", 1, SEQUENCES, "return $sorted(a);"},
    {"sort", "Ints", 1, SEQUENCES, "$sort(a);"},
    {"sort", "Strings", 1, SEQUENCES, "$sort(a);"},
    {"sort", "Float64s", 1, SEQUENCES, "$sort(a);"},
    {"sort", "IntsAreSorted", 1, SEQUENCES, "return $sorted(a);"},
    {"sort", "StringsAreSorted", 1, SEQUENCES, "return $sorted(a);"},
    {"sort", "Float64sAreSorted", 1, SEQUENCES, "return $sorted(a);"},
    {"sort", "SearchInts", 2, SEQUENCES, "return $search(a,b);"},
    {"sort", "SearchStrings", 2, SEQUENCES, "return $search(a,b);"},
    {"sort", "SearchFloat64s", 2, SEQUENCES, "return $search(a,b);"},
    {"path path/filepath", "Match", 2, PATHS | ERRORS, "return $match(a,b);"},
    {"path/filepath", "Rel", 2, PATHS | ERRORS, "return $relative(a,b);"},
    {"path/filepath", "SplitList", 1, PATHS | SEQUENCES,
     "return $array(a.length?a.split(':'):[],null,null,'');"},
    {"path/filepath", "IsLocal", 1, PATHS,
     "const p=$clean(a);return "
     "a.length>0&&!p.startsWith('/')&&p!=='..'&&!p.startsWith('../');"},
    {"path/filepath", "Localize", 1, PATHS | ERRORS,
     "if(a!=='.'){const parts=a.split('/');for(let i=0;i<parts.length;i++){const "
     "v=parts[i];if(!v.length||v==='.'||v==='..'||v.includes(String.fromCharCode(0)))"
     "return ['',$error('invalid path',[])];}}return [a,{nilFlag:true}];"},
    {"path/filepath", "VolumeName", 1, PATHS, "return '';"},
    {"path/filepath", "HasPrefix", 2, PATHS, "return a.startsWith(b);"},
    {"path/filepath", "FromSlash", 1, PATHS, "return a;"},
    {"path/filepath", "ToSlash", 1, PATHS, "return a;"},
    {"path path/filepath", "Clean", 1, PATHS, "return $clean(a);"},
    {"path path/filepath", "Base", 1, PATHS,
     "if(!a.length)return '.';let n=a.length;while(n>0&&a[n-1]==='/')n--;if(!n)return "
     "'/';const s=a.slice(0,n);return s.slice(s.lastIndexOf('/')+1);"},
    {"path path/filepath", "Dir", 1, PATHS,
     "return $clean(a.slice(0,a.lastIndexOf('/')+1));"},
    {"path path/filepath", "Ext", 1, PATHS,
     "const i=a.lastIndexOf('.');return i>a.lastIndexOf('/')?a.slice(i):'';"},
    {"path path/filepath", "IsAbs", 1, PATHS, "return a.startsWith('/');"},
    {"path path/filepath", "Join", -1, PATHS,
     "let i=0;while(i<a.length&&!a[i].length)i++;return "
     "i===a.length?'':$clean(a.slice(i).join('/'));"},
    {"path path/filepath", "Split", 1, PATHS,
     "const i=a.lastIndexOf('/')+1;return [a.slice(0,i),a.slice(i)];"},
    {"errors", "New", 1, ERRORS, "return $error(a,[]);"},
    {"errors", "Unwrap", 1, ERRORS, "return a.cause?a.cause:{nilFlag:true};"},
    {"errors", "As", 2, ERRORS,
     "const target=b.get();const e=$findError(a,target.$kind);if(e.nilFlag)return "
     "false;b.set(e);return true;"},
    {"errors", "Is", 2, ERRORS, "return $isError(a,b);"},
    {"errors", "Join", -1, ERRORS,
     "const parts:any[]=[];const children:any[]=[];for(let "
     "i=0;i<a.length;i++){if(!a[i].nilFlag){parts.push(a[i].$go_Error());children.push("
     "a[i]);}}return parts.length?$error(parts.join('\\n'),children):{nilFlag:true};"},
    {"fmt", "Errorf", -1, PRINTING | ERRORS,
     "const parts:any[]=[];const msg=$sprintf(a,parts);const "
     "e=$error(msg,parts);if(parts.length===1)e.cause=parts[0];return e;"},
    {"fmt", "Sprint", -1, PRINTING, "return $sprint(a,false);"},
    {"fmt", "Sprintln", -1, PRINTING, "return $sprint(a,true)+'\\n';"},
    {"fmt", "Sprintf", -1, PRINTING, "return $sprintf(a,[]);"},
    {"math", "Round", 1, MATH, "return a<0?-Math.round(-a):Math.round(a);"},
    {"math", "RoundToEven", 1, MATH,
     "const f=Math.floor(a);return a-f===0.5?(f%2===0?f:f+1):Math.round(a);"},
    {"math", "Mod", 2, MATH, "return a%b;"},
    {"math", "Dim", 2, MATH, "return Math.max(a-b,0);"},
    {"math", "Exp2", 1, MATH, "return Math.pow(2,a);"},
    {"math", "Pow10", 1, MATH, "return Math.pow(10,a);"},
    {"math", "Inf", 1, MATH, "return a<0?-Infinity:Infinity;"},
    {"math", "NaN", 0, MATH, "return NaN;"},
    {"math", "IsNaN", 1, MATH, "return a!==a;"},
    {"math", "IsInf", 2, MATH, "return (b>=0&&a===Infinity)||(b<=0&&a===-Infinity);"},
    {"math", "Signbit", 1, MATH, "return a<0||(a===0&&1/a<0);"},
    {"math", "Copysign", 2, MATH,
     "return (b<0||(b===0&&1/b<0))?-Math.abs(a):Math.abs(a);"},
};
#define LIB_COUNT (sizeof library / sizeof library[0])

static size_t bind_adapter(Parser *p, Text path, Text member) {
  for (size_t i = 0; i < LIB_COUNT; i++) {
    const LibraryFunction *fn = &library[i];
    if (!word(path, fn->packages) || !same(member, fn->member)) {
      continue;
    }
    if (!p->adapters) {
      p->adapters = source_alloc(p->src->arena, LIB_COUNT);
    }
    p->adapters[i] = 1;
    p->libraries |= fn->uses;
    if (fn->uses & PIPE) {
      p->channels = 1;
    }
    if (fn->uses & (SEQUENCES | TEXT | BYTES)) {
      p->collections = 1;
    }
    return i;
  }
  return LIB_COUNT;
}

static Text adapter_call(Parser *p, Text path, Text member) {
  size_t i = bind_adapter(p, path, member);
  if (i == LIB_COUNT) {
    return NULL;
  }
  const LibraryFunction *fn = &library[i];
  if (fn->uses == JSON_OPTIONS && !at(p, "(")) {
    return format(p, "$lib%zu", i);
  }
  if (fn->arity < 0) {
    return format(p, "$lib%zu([%s])", i, arguments(p));
  }
  need(p, "(");
  Text args = "";
  for (int k = 0; k < fn->arity; k++) {
    if (k) {
      need(p, ",");
    }
    Text v = expression(p, 1);
    args = format(p, "%s%s%s", args, k ? "," : "", v);
  }
  take(p, ",");
  need(p, ")");
  return format(p, "$lib%zu(%s)", i, args);
}

static void library_helpers(Parser *p) {
  if ((p->libraries & POINTERS) || (p->libraries & FINALIZERS) == FINALIZERS) {
    emit(p, "function $pointer(cell:any):any{return "
            "{cell:cell,get:()=>cell.value,set:(v:any)=>{cell.value=v;}};}");
  }
  if (p->libraries & JSON_OPTIONS) {
    emit(p, "function $jsonGet(opts:any,set:any):any{const mask=set(true).mask;return "
            "[(opts.bits&mask)!==0,(opts.mask&mask)!==0];}");
  }
  if ((p->libraries & JSON_IO) == JSON_IO) {
    json_helpers(p);
  }
  if ((p->libraries & OS_INFO) == OS_INFO) {
    os_helpers(p);
  }
  if ((p->libraries & OS_FILES) == OS_FILES) {
    file_helpers(p);
  }
  if (p->frames) {
    runtime_helpers(p);
  }
  text_helpers(p);
  coordination_helpers(p);
  if ((p->libraries & STDIO) == STDIO) {
    stdio_helpers(p);
  }
  if ((p->libraries & LOGGING) == LOGGING) {
    log_helpers(p);
  }
  if ((p->libraries & CLOCK) == CLOCK) {
    clock_helpers(p);
  }
  if ((p->libraries & FLOAT_TEXT) == FLOAT_TEXT) {
    float_text_helpers(p);
  }
  if ((p->libraries & CONVERT) == CONVERT) {
    convert_helpers(p);
  }
  if ((p->libraries & STREAMS) == STREAMS) {
    stream_helpers(p);
  }
  if ((p->libraries & RUNES) == RUNES) {
    rune_helpers(p);
  }
  if (p->libraries & (ORDER | SEQUENCES | TEXT | BYTES)) {
    emit(p, "function $compare(a:any,b:any):number{if(a!==a)return "
            "b!==b?0:-1;if(b!==b)return 1;return a<b?-1:a>b?1:0;}");
  }
  if (p->libraries & SEQUENCES) {
    sequence_helpers(p);
    emit(p,
         "function $seqCompare(a:any,b:any,eq:boolean):number{const "
         "n=Math.min(a.length,b.length);for(let i=0;i<n;i++){const "
         "x=$read(a,i),y=$read(b,i);if(eq&&x!==y)return 1;const "
         "c=$compare(x,y);if(c!==0)return c;}return $compare(a.length,b.length);}"
         "function $extreme(a:any,sign:number):any{let v=$read(a,0);for(let "
         "i=1;i<a.length;i++){const "
         "x=$read(a,i);if(x!==x||$compare(x,v)===sign)v=x;}return v;}"
         "function $shorten(a:any,n:number):any{if(n===a.length)return a;for(let "
         "i=n;i<a.length;i++)$store(a,i,a.zero);return $part(a,0,n,null);}"
         "function $search(a:any,x:any):number{let l=0;let h=a.length;while(l<h){const "
         "m=Math.floor((l+h)/2);if($compare($read(a,m),x)<0)l=m+1;else h=m;}return l;}"
         "function $sort(a:any):void{const "
         "v=$values(a);v.sort((x:any,y:any)=>$compare(x,y));for(let "
         "i=0;i<v.length;i++)$store(a,i,v[i]);}"
         "function $sorted(a:any):boolean{for(let "
         "i=1;i<a.length;i++)if($compare($read(a,i-1),$read(a,i))>0)return "
         "false;return true;}");
  }
  if ((p->libraries & (PATHS | ERRORS)) == (PATHS | ERRORS)) {
    path_helpers(p);
  }
  if (p->libraries & PATHS) {
    emit(p, "function $clean(s:string):string{const abs=s.startsWith('/');const "
            "parts=s.split('/');const out:string[]=[];for(let "
            "i=0;i<parts.length;i++){const "
            "k=parts[i];if(!k.length||k==='.')continue;if(k==='..'){if(out.length&&out["
            "out.length-1]!=='..'){out.pop();continue;}if(abs)continue;}out.push(k);}"
            "return abs?'/'+out.join('/'):out.length?out.join('/'):'.';}");
  }
  if (p->libraries & ERRORS) {
    emit(p,
         "function $findError(e:any,kind:any):any{if(e.nilFlag)return "
         "e;if(!kind||e.$kind===kind)return e;if(e.children){for(let "
         "i=0;i<e.children.length;i++){const "
         "child=$findError(e.children[i],kind);if(!child.nilFlag)return child;}}return "
         "{nilFlag:true};}function $asType(e:any,kind:string):any{const "
         "r=$findError(e,kind);return [r,!r.nilFlag];}");
    emit(p, "function $error(msg:string,children:any[]):any{return "
            "{$go_Error:()=>msg,children:children,nilFlag:false};}function "
            "$isError(e:any,t:any):boolean{if(e===t)return true;if(e.nilFlag)return "
            "t.nilFlag===true;if(!e.children)return false;for(let "
            "i=0;i<e.children.length;i++)if($isError(e.children[i],t))return "
            "true;return false;}");
  }
  if (p->libraries & PRINTING) {
    emit(p, "function $sprint(a:any[],line:boolean):string{let s='';for(let "
            "i=0;i<a.length;i++){if(i&&(line||(typeof a[i]!=='string'&&typeof "
            "a[i-1]!=='string')))s+=' ';s+=String(a[i]);}return s;}"
            "function $sprintf(a:any[],parts:any[]):string{const f=a[0];let s='';let "
            "n=1;for(let "
            "i=0;i<f.length;i++){if(f[i]!=='%'){s+=f[i];continue;}i++;const "
            "v=f[i];if(v==='%'){s+='%';continue;}const "
            "x=a[n++];if(v==='w'){parts.push(x);s+=x.$go_Error();}else "
            "if(v==='x'||v==='X'||v==='o'||v==='b'){const "
            "digits=x.toString(v==='o'?8:v==='b'?2:16);s+=v==='X'?digits.toUpperCase():"
            "digits;}else if(v==='d'||v==='s'||v==='v'||v==='t')s+=String(x);else "
            "throw 'unsupported format verb';}return s;}");
  }
  for (size_t i = 0; p->adapters && i < LIB_COUNT; i++) {
    if (p->adapters[i]) {
      const LibraryFunction *f = &library[i];
      Text parameters = f->arity < 0 ? "a:any[]" : "";
      for (int k = 0; k < f->arity; k++) {
        parameters = format(p, "%s%s%c:any", parameters, k ? "," : "", 'a' + k);
      }
      emit(p, format(p, "function $lib%zu(%s):any{%s}\n", i, parameters, f->body));
    }
  }
}
