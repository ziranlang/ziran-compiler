/* Sample the execution engine at Go statement boundaries. Track slice stores
 * weakly so that profiles never keep their backing arrays alive. */
static void profile_helpers(Parser *p) {
  emit(
      p,
      "const $threads:any[]=[];const $blocks:any[]=[];const $mutexes:any[]=[];const "
      "$samples:any[]=[];const $allocations:any[]=[];"
      "let $blockRate=0;let $mutexRate=0;let $cpuRate=0;let $nextSample=0;"
      "function $record(pcs:any[]):any{const "
      "stack=$array(pcs.slice(0,32),null,null,0);return "
      "{$go_Stack:()=>stack,$go_Stack0:$array(pcs.slice(0,32),32,32,0)};}"
      "function $records(dst:any,items:any[]):any{const "
      "n=items.length;if(n>(dst.length||0))return [n,false];for(let "
      "i=0;i<n;i++)dst.data[dst.start+i]=items[i];return [n,true];}"
      "function $currentStack():any{return $record($stackPCs($task().frames,0));}"
      "function $running():any[]{const out:any[]=[];for(let "
      "i=0;i<$tasks.length;i++)out.push($record($stackPCs($tasks[i].frames,0)));return "
      "out;}"
      "function $blocked(start:number,mutex:boolean):void{const "
      "elapsed=Math.max(1,$mono()-start);const "
      "rate=mutex?$mutexRate:$blockRate;if(!rate)return;if(rate>1&&Math.random()<(1-("
      "mutex?1:elapsed)/rate))return;const records=mutex?$mutexes:$blocks;const "
      "pc=$task().frames[$task().frames.length-1].pc;let "
      "i=0;while(i<records.length&&records[i].pc!==pc)i++;if(i===records.length){const "
      "r=$currentStack();r.pc=pc;r.$go_Count=0;r.$go_Cycles=0;records.push(r);}records["
      "i].$go_Count++;records[i].$go_Cycles+=elapsed;}"
      "function "
      "$sample(pc:number):void{if(!$threads.length)$threads.push($currentStack());if($"
      "cpuRate){const "
      "now=$mono();if(now>=$nextSample){$samples.push($currentStack());$nextSample=now+"
      "1000000000/$cpuRate;}}"
      "}"
      "function $trackSlice(a:any,width:number):any{if(a.capacity){const "
      "r=$currentStack();r.ref=new "
      "WeakRef(a.data);r.$go_AllocBytes=a.capacity*width;r.$go_AllocObjects=1;r.$go_"
      "FreeBytes=0;r.$go_FreeObjects=0;r.$go_InUseBytes=()=>r.$go_AllocBytes-r.$go_"
      "FreeBytes;r.$go_InUseObjects=()=>r.$go_AllocObjects-r.$go_FreeObjects;$"
      "allocations.push(r);}return a;}");
}
