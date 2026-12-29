/* Scheduling runs a queued goroutine at each blocking point. Conditions
 * enqueue a waiter before releasing the lock and reacquire it on return. */
static void coordination_helpers(Parser *p) {
  if ((p->libraries & SYNC) == SYNC) {
    emit(
        p,
        "function $once(f:any):any{let state=0;let result:any=null;return "
        "()=>{if(state===0){state=1;try{result=f();state=2;}catch(err){result=err;"
        "state=3;}}while(state===1)$yield();if(state===3)throw result;return result;};}"
        "function $mutex():any{let locked=false;return "
        "{$go_Lock:()=>{while(locked)$yield(true);locked=true;},$go_TryLock:()=>{if("
        "locked)"
        "return false;locked=true;return true;},$go_Unlock:()=>{if(!locked)throw "
        "'sync: unlock of unlocked mutex';locked=false;}};}"
        "function $condition(lock:any):any{const waiters:any[]=[];const "
        "signal=()=>{if(waiters.length){const w=waiters.shift();w.done=true;}};return "
        "{$go_L:lock,$go_Signal:signal,$go_Broadcast:()=>{while(waiters.length)signal()"
        ";},$go_Wait:()=>{const "
        "w={done:false};waiters.push(w);lock.$go_Unlock();while(!w.done)$yield();lock.$"
        "go_Lock();}};}");
  }
  if ((p->libraries & CONTEXT) == CONTEXT) {
    emit(p,
         "const $canceled=$error('context canceled',[]);"
         "function "
         "$context(parent:any,owned:boolean,detach:boolean,key:any,value:any):any{"
         "const nil={nilFlag:true};const base=detach?null:parent.state;const "
         "state:any=owned||detach?{err:nil,cause:nil,done:owned?{closed:false,values:[]"
         ",zero:{}}:nil,deadline:base?base.deadline:null,children:[],hooks:[]}:base;"
         "const "
         "cancel=(err:any,cause:any)=>{if(!state.err.nilFlag)return;state.err=err;"
         "state.cause=cause;state.done.closed=true;if(base){const "
         "index=base.children.indexOf(cancel);if(index>=0)base.children.splice(index,1)"
         ";}while(state.children.length){const "
         "child=state.children.pop();child(err,cause);}while(state.hooks.length){const "
         "hook=state.hooks.shift();hook();}};"
         "if(owned){if(!base.err.nilFlag)cancel(base.err,base.cause);else "
         "if(!base.done.nilFlag)base.children.push(cancel);}return "
         "{state:state,cancel:cancel,$go_Deadline:()=>[state.deadline,!!state.deadline]"
         ",$go_Done:()=>state.done,$go_Err:()=>state.err,$go_"
         "Value:(k:any)=>key!==null&&key===k?value:parent?parent.$go_Value(k):nil};}"
         "const $background=$context(null,false,true,null,null);const "
         "$todo=$context(null,false,true,null,null);"
         "function $onCancel(ctx:any,f:any):any{let active=true;const "
         "start=()=>{if(active){active=false;$ready.push(f);}};if(!ctx.state.err."
         "nilFlag)start();else "
         "if(!ctx.state.done.nilFlag)ctx.state.hooks.push(start);return ()=>{const "
         "was=active;active=false;return was;};}");
  }
}
