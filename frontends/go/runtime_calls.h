{"runtime", "Caller", 1, RUNTIME,
 "const f=$task().frames;const x=f[f.length-1-a];return "
 "x?[x.pc,x.file,x.line,true]:[0,'',0,false];"},
    {"runtime", "Callers", 2, RUNTIME,
     "const pcs=$stackPCs($task().frames,Math.max(0,a-1));return "
     "$copy(b,$array(pcs,null,null,0));"},
    {"runtime", "CallersFrames", 1, RUNTIME, "return $walk($values(a));"},
    {"runtime", "FuncForPC", 1, RUNTIME, "return $func(a);"},
    {"runtime", "Stack", 2, RUNTIME, "return $copy(a,$bytes($traceback(b)));"},
    {"runtime", "Goexit", 0, RUNTIME, "throw {goExit:true};"},
    {"runtime", "Gosched", 0, RUNTIME, "if($ready.length)$dispatch();"},
    {"runtime", "NumGoroutine", 0, RUNTIME, "return $tasks.length+$ready.length;"},
    {"runtime", "CPUProfile", 0, RUNTIME, "$panic('CPUProfile no longer available');"},
    {"runtime", "NumCPU", 0, RUNTIME, "return $nCPU;"},
    {"runtime", "GOMAXPROCS", 1, RUNTIME,
     "const old=$maxCPU;if(a>0)$maxCPU=a;return old;"},
    {"runtime", "SetDefaultGOMAXPROCS", 0, RUNTIME, "$maxCPU=$inspect.cpuCount();"},
    {"runtime", "LockOSThread", 0, RUNTIME,
     "const t=$task();const tid=$idField(0,3);if(tid<0||t.locks&&t.tid!==tid)throw "
     "'thread binding failed';t.tid=tid;t.locks++;"},
    {"runtime", "UnlockOSThread", 0, RUNTIME,
     "const t=$task();if(t.locks){if($idField(0,3)!==t.tid)throw 'thread binding "
     "lost';t.locks--;}"},
    {"runtime", "GC", 0, RUNTIME, "$inspect.collect();$gcCycles++;"},
    {"runtime", "KeepAlive", 1, RUNTIME, "$inspect.retain(a);"},
    {"runtime", "ReadMemStats", 1, RUNTIME,
     "const "
     "n=$inspect.heapBytes();a.set({$go_Alloc:n,$go_HeapAlloc:n,$go_NumGC:$gcCycles,$"
     "go_NumForcedGC:$gcCycles});"},
    {"runtime", "NumCgoCall", 0, RUNTIME, "return $cgo.calls;"},
    {"runtime", "SetCgoTraceback", 4, RUNTIME,
     "if(a!==0)$panic('unsupported "
     "version');if($cgo.trace&&(!$cgo.trace.nilFlag||!$cgo.context.nilFlag||!$cgo."
     "symbol.nilFlag))$panic('call SetCgoTraceback only "
     "once');$cgo.trace=b;$cgo.context=c;$cgo.symbol=d;"},
    {"runtime", "Version", 0, RUNTIME, "return 'go1.27 (Ziran ZX)';"},
    {"runtime", "GOROOT", 0, RUNTIME, "return $goRoot;"},
