/* A suspended call delegates to the callee's generator. Return through the
 * caller’s dispatcher after suspension. Defer a synchronous resume until the
 * registration callback returns. Every suspension has its own single-use continuation.
 */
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
    "resumed=true;if(inside){next=v;bad=error;}"
    "else if(completion.context&&completion.context.resumeStep)"
    "completion.context.resumeStep(()=>step(v,error));else step(v,error);}"
    "try{result.value({context:completion.context,resume:(v:any)=>resume(v,false),"
    "resumeWithException:(e:any)=>resume(e,true)});}"
    "catch(e){inside=false;step(e,true);return;}"
    "inside=false;if(resumed)step(next,bad);}"
    "step(undefined,false);}";

/* The ZX isolate has one running continuation. Transfer ownership before
 * resuming the next waiter so a new caller cannot bypass a queued lock. */
static const char mutex_support[] =
    "class $KMutex {"
    "isLocked:boolean;owner:any=null;waiting:any[]=[];"
    "constructor(locked:boolean=false){this.isLocked=locked;}"
    "holdsLock(owner:any):boolean{return this.isLocked&&this.owner===owner;}"
    "tryLock(owner:any=null):boolean{"
    "if(this.isLocked){if(owner!==null&&owner===this.owner)"
    "throw {$exception:'IllegalStateException',message:'Already locked by this owner'};"
    "return false;}this.owner=owner;this.isLocked=true;return true;}"
    "*lock(owner:any=null):Generator<any,any,any>{if(!this.tryLock(owner)){"
    "yield (resume:any)=>{const job=resume.context&&resume.context.job;"
    "if(job&&job.isCancelled){resume.resumeWithException(job.cause);return;}"
    "const waiter={owner,resume,job};this.waiting.push(waiter);"
    "if(job)job.cancelWait=()=>{this.waiting.splice(this.waiting.indexOf(waiter),1);"
    "resume.resumeWithException(job.cause);};};}}"
    "unlock(owner:any=null){"
    "if(!this.isLocked||(owner!==null&&this.owner!==owner))"
    "throw {$exception:'IllegalStateException',message:'Invalid mutex owner'};"
    "if(this.waiting.length===0){this.owner=null;this.isLocked=false;return;}"
    "const waiter=this.waiting.shift();this.owner=waiter.owner;"
    "if(waiter.job)waiter.job.cancelWait=null;waiter.resume.resume(undefined);}"
    "*withLock(action:any):Generator<any,any,any>{yield* this.lock();"
    "try{return yield* action();}finally{this.unlock();}}"
    "}\n";
