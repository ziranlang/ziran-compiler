/* PCs identify source statements in this image, independently of host JITs. */
static void runtime_helpers(Parser *p) {
  if ((p->libraries & FINALIZERS) == FINALIZERS) {
    emit(p, "const $cleanups=new "
            "FinalizationRegistry<any>((r:any)=>{r.fn(r.arg);});const $finalizers=new "
            "FinalizationRegistry<any>((r:any)=>{r.fn($pointer(r.cell));});function "
            "$cleanupHandle(token:any):any{return "
            "{$go_Stop:()=>{$cleanups.unregister(token);}};}");
  }
  if ((p->libraries & TRACING) == TRACING) {
    trace_helpers(p);
  }
  if ((p->libraries & PROFILING) == PROFILING) {
    profile_helpers(p);
  } else {
    emit(p, "function $trackSlice(a:any,width:number):any{return a;}");
  }
  if (p->runtime) {
    emit(p, "const $goRoot=$envValue('GOROOT');const $nCPU=$inspect.cpuCount();let "
            "$maxCPU=Number($envValue('GOMAXPROCS'));if(!($maxCPU>0))$maxCPU=$nCPU;let "
            "$gcCycles=0;const $cgo:any={calls:0};");
  }
  emit(p,
       "const $pcs:any[]=[];const $tasks:any[]=[{id:1,frames:[],locks:0}];let "
       "$nextTask=1;"
       "function $task():any{return $tasks[$tasks.length-1];}"
       "function $dispatch():void{const "
       "run=$ready[0];$ready.shift();$tasks.push({id:++$nextTask,frames:[],locks:0});"
       "try{run();}"
       "catch(e){const err:any=e;if(!err.goExit)throw e;}finally{$tasks.pop();}}"
       "function $enter(name:string,file:string,entry:number,line:number):void{const "
       "frames=$task().frames;frames.push({name:name,file:file,entry:entry,pc:entry,"
       "line:line});$location(entry,line);}"
       "function $leave():void{$task().frames.pop();}"
       "function $location(pc:number,line:number):void{const f=$task().frames;const "
       "x=f[f.length-1];x.pc=pc;x.line=line;");
  if (!p->runtime) {
    emit(p, "}");
    return;
  }
  emit(p, "if(!$pcs[pc])$pcs[pc]={name:x.name,file:x."
          "file,entry:x.entry,line:line};");
  if ((p->libraries & PROFILING) == PROFILING) {
    emit(p, "$sample(pc);");
  }
  if ((p->libraries & TRACING) == TRACING) {
    emit(p, "if($tracing&&$mono()-$stamp>=1000000)$traceHeap();");
  }
  emit(p,
       "}"
       "function $func(pc:number):any{const f=$pcs[pc];if(!f)return $none();return "
       "{$go_Name:()=>f.name,$go_Entry:()=>f.entry,$go_FileLine:(k:number)=>{const "
       "v=$pcs[k];return v&&v.entry===f.entry?[v.file,v.line]:['',0];}};}"
       "function $stackPCs(frames:any[],skip:number):any[]{const out:any[]=[];for(let "
       "i=frames.length-1-skip;i>=0;i--)out.push(frames[i].pc);return out;}"
       "function $walkPCs(pcs:any[]):any{let i=0;return {$go_Next:()=>{const "
       "pc=pcs[i++];const f=$pcs[pc];if(!f)return "
       "[{$go_PC:0,$go_Function:'',$go_File:'',$go_Line:0,$go_Entry:0,$go_Func:$none()}"
       ",false];return "
       "[{$go_PC:pc,$go_Function:f.name,$go_File:f.file,$go_Line:f.line,$go_Entry:f."
       "entry,$go_Func:$func(pc)},i<pcs.length];}};}"
       "function $traceback(all:boolean):string{let s='';for(let "
       "i=$tasks.length-1;i>=0;i--){const t=$tasks[i];s+='goroutine "
       "'+t.id+(i===$tasks.length-1?' [running]:\\n':' [waiting]:\\n');for(let "
       "j=t.frames.length-1;j>=0;j--){const "
       "f=t.frames[j];s+=f.name+'()\\n\\t'+f.file+':'+f.line+'\\n';}if(!all)break;}"
       "return s;}");
}
