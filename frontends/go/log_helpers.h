static void log_helpers(Parser *p) {
  emit(p,
       "function $padded(n:number,w:number):string{const s=String(n);return "
       "'0'.repeat(Math.max(0,w-s.length))+s;}"
       "function $logger(dst:any,prefix:string,flags:number):any{const "
       "output=(depth:number,msg:string)=>{let s=(flags&64)?'':prefix;if(flags&7){let "
       "t=$now();if(flags&32)t=t.$go_UTC();if(flags&1)s+=$padded(t.$go_Year(),4)+'/"
       "'+$padded(t.$go_Month(),2)+'/'+$padded(t.$go_Day(),2)+' "
       "';if(flags&6){s+=$padded(t.$go_Hour(),2)+':'+$padded(t.$go_Minute(),2)+':'+$"
       "padded(t.$go_Second(),2);if(flags&4)s+='.'+$padded(Math.floor(t.ns/"
       "1000),6);s+=' ';}}if(flags&24){const frames=$task().frames;const "
       "caller=frames[frames.length-depth];let "
       "file=caller?caller.file:'???';if(flags&16)file=file.slice(file.lastIndexOf('/"
       "')+1);s+=file+':'+(caller?caller.line:0)+': "
       "';}if(flags&64)s+=prefix;s+=msg;if(!s.endsWith('\\n'))s+='\\n';"
       "return dst.$go_Write($bytes(s))[1];};return "
       "{$go_Flags:()=>flags,$go_SetFlags:(v:number)=>{flags=v;},$go_Prefix:()=>prefix,"
       "$go_SetPrefix:(v:string)=>{prefix=v;},$go_Writer:()=>dst,$go_SetOutput:(v:any)="
       ">{dst=v;},$go_Output:output,$go_Print:(...v:any[])=>{output(1,$sprint(v,false))"
       ";},$go_Printf:(...v:any[])=>{output(1,$sprintf(v,[]));},$go_Println:(...v:any[]"
       ")=>{output(1,$sprint(v,true));}};}"
       "const $defaultLog=$logger($stderr,'',3);function "
       "$logPanic(s:string):void{$defaultLog.$go_Output(1,s);$panic(s);}");
}
