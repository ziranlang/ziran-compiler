/* A suspended call delegates to the callee's generator. Resume immediately
 * on the caller's stack, but defer a synchronous resume until the registration
 * callback returns. Every suspension has its own single-use continuation. */
static const char coroutine_support[] =
    "type "
    "Continuation<T>={context:any,resume:(v:T)=>void,resumeWithException:(e:any)=>void}"
    ";"
    "type Result<T>={getOrThrow:()=>T,exceptionOrNull:()=>any};"
    "const $emptyContext={};"
    "function $startCoroutine(work:any,completion:any){"
    "const iter=work();"
    "function step(value:any,failed:boolean){"
    "let result:any;"
    "try{result=failed?iter.throw(value):iter.next(value);}"
    "catch(e){completion.resumeWith({getOrThrow:()=>{throw "
    "e;},exceptionOrNull:()=>e});return;}"
    "if(result.done){completion.resumeWith({getOrThrow:()=>result.value,"
    "exceptionOrNull:()=>null});return;}"
    "let resumed=false,inside=true,next:any,bad=false;"
    "function resume(v:any,error:boolean){"
    "if(resumed)throw {$exception:'IllegalStateException',message:'Already resumed'};"
    "resumed=true;if(inside){next=v;bad=error;}else step(v,error);}"
    "try{result.value({context:completion.context,resume:(v:any)=>resume(v,false),"
    "resumeWithException:(e:any)=>resume(e,true)});}"
    "catch(e){inside=false;step(e,true);return;}"
    "inside=false;if(resumed)step(next,bad);}"
    "step(undefined,false);}";
