/* Go trace v2 batches. Clock snapshots align monotonic ZX timestamps with
 * wall time. Each read transfers ownership of a complete byte buffer. */
static void trace_helpers(Parser *p) {
  emit(
      p,
      "let $tracing=false;let $headerRead=false;const $chunks:any[]=[];let "
      "$stamp=0;let $worker=0;"
      "function "
      "$varint(out:any[],n:number):void{while(n>=128){out.push(128+n%128);n=Math.floor("
      "n/128);}out.push(n);}"
      "function $batch(t:number,body:any[]):void{const "
      "out:any[]=[1,1];$varint(out,$worker);$varint(out,t);$varint(out,body.length);"
      "for(let "
      "i=0;i<body.length;i++)out.push(body[i]);$chunks.push($array(out,null,null,0));}"
      "function $traceHeap():void{if(!$tracing)return;const "
      "t=Math.max($stamp+1,$mono());const "
      "data:any[]=[37,1];$varint(data,$inspect.heapBytes());$batch(t,data);$stamp=t+1;}"
      "function $startTrace():any{if($tracing||$chunks.length)return $error('tracing "
      "is already "
      "enabled',[]);$tracing=true;$headerRead=false;$worker=$idField(0,3);$stamp=$mono("
      ");const wall=$clockRead(0);const "
      "sync:any[]=[50,8];$varint(sync,1000000000);sync.push(51);sync.push(1);$varint("
      "sync,$stamp);$varint(sync,wall[1]);$varint(sync,wall[2]);$batch($stamp,sync);"
      "const "
      "info:any[]=[13,1,0,1,25,1];$varint(info,$task().id);$varint(info,$worker);info."
      "push(2);info.push(9);info.push(1);$varint(info,$maxCPU);info.push(0);$batch($"
      "stamp,info);$stamp+=3;$traceHeap();return $none();}"
      "function "
      "$stopTrace():void{if(!$tracing)return;$traceHeap();$tracing=false;$chunks.push($"
      "array([52],null,null,0));}"
      "function $readTrace():any{if(!$headerRead){$headerRead=true;return $bytes('go "
      "1.26 "
      "trace'+String.fromCharCode(0,0,0));}while(!$chunks.length&&$tracing)$yield();if("
      "!$chunks.length){$headerRead=false;return $nil($array([],0,0,0));}return "
      "$chunks.shift();}");
}
