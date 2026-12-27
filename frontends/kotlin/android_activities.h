/* Each window owns its composition. The host provides invalidation and finish
 * callbacks and retains the returned handle until that window is destroyed. */
static Text android_activity_support(Parser *p) {
  Text cases = "";
  for (Binding *b = p->android_activities; b; b = b->next) {
    cases = fmt(p, "%sif(name==='%s')activity=new %s();\n", cases, b->name, b->value);
  }
  return fmt(
      p,
      "import {createComposition as $create,composeView as $view,disposeComposition as "
      "$dispose,"
      "saveComposition as $saveRoot,restoreComposition as $restoreRoot} from "
      "'ziran/ui/composition';\n"
      "function $activityInput(wire:any){const value=new "
      "$KIntent(wire.action===undefined?null:wire.action);"
      "value.component=wire.component;value.packageName=wire.packageName??null;value."
      "flags=wire.flags??0;"
      "if(wire.extras)value.extras=wire.extras;if(typeof "
      "wire.data==='string')value.data=$AndroidUri.parse(wire.data);return value;}\n"
      "class $KComponentActivity extends $KContext{\n"
      "intent!:$KIntent;isFinishing=false;$finish:any;$frame:any;$root:any=null;$saved:"
      "$"
      "KBundle|null=null;$dead=false;\n"
      "get $localActivity(){return this;}\n"
      "get applicationContext():$KContext{return $kReceiverApp;}get "
      "application():$KApplication{return $kReceiverApp;}\n"
      "$backHandlers:any[]=[];"
      "$key(event:any):boolean{if(this.$dead||event.key!=='Escape')return false;"
      "for(let i=this.$backHandlers.length-1;i>=0;i--){const "
      "item=this.$backHandlers[i];"
      "if(item.enabled){item.run();return true;}}return false;}\n"
      "setIntent(value:$KIntent){this.intent=value;}\n"
      "finish(){if(!this.$dead&&!this.isFinishing){this.$finish();this.isFinishing="
      "true;}}\n"
      "onCreate(saved:$KBundle|null){this.$saved=saved;}onNewIntent(value:$KIntent){}"
      "onDestroy(){}\n"
      "setContent(content:any){if(this.$dead)throw new Error('Destroyed activity');"
      "if(this.$root)$dispose(this.$root);this.$root=$create(content,this.$frame);"
      "if(this.$saved){$restoreRoot(this.$root,this.$saved.composition);this.$saved="
      "null;}this.$frame();}\n"
      "}\n"
      "export function "
      "AndroidCurrentActivityService(frame:()=>void,saved:unknown[]|null=null):any{"
      "const call=$kService('activity-results');"
      "function request(op:string):any{const data=call(JSON.stringify({op}));"
      "const reply=data?JSON.parse(data):null;"
      "if(!reply||reply.ok!==true)throw new Error('Android activity '+op+': "
      "'+(reply?.error ?? 'unavailable'));"
      "return reply;}"
      "const wire=request('currentIntent').intent;"
      "if(!wire?.component?.className)throw new Error('Missing Android activity "
      "component');"
      "return AndroidActivityService(wire,frame,()=>{request('finish');},saved); }\n"
      "export function "
      "AndroidActivityService(wire:any,frame:()=>void,finish:()=>void,saved:unknown[]|"
      "null=null):any{\n"
      "const name=wire.component.className;let activity:any=null;\n"
      "if(!$kReceiverApp){%s}\n%s"
      "if(!activity)throw new Error('No Android activity for '+name);\n"
      "activity.intent=$activityInput(wire);activity.$frame=frame;activity.$finish="
      "finish;\n"
      "function live(){if(activity.$dead)throw new Error('Destroyed activity');}\n"
      "function "
      "dispose(){activity.$dead=true;if(activity.$root)$dispose(activity.$root);"
      "activity.$root=null;}\n"
      "try{activity.onCreate(saved===null?null:new "
      "$KBundle(saved));}catch(error){dispose();throw error;}\n"
      "return "
      "{onDocumentKeyDown:(event:any)=>activity.$key(event),view:()=>{live();return "
      "activity.$root?$view(activity.$root)():null;},"
      "newIntent:(input:any)=>{live();activity.onNewIntent($activityInput(input));},"
      "save:()=>{live();return activity.$root?$saveRoot(activity.$root):[];},"
      "destroy:()=>{if(!activity.$dead){try{activity.onDestroy();}finally{dispose();}}}"
      "};}\n",
      p->android_application ? "throw new Error('Android Application has not started');"
                             : "AndroidApplicationService('android.app.Application');",
      cases);
}

/* A source set launched directly needs a ZX window. Imported Kotlin modules
 * leave window ownership to their caller. Resolve the activity lazily so a
 * background service can initialize the package without an attached window. */
static const char android_activity_window[] =
    "import {signal as $signal} from 'ziran';\n"
    "const $activityTick=$signal(0);let $activityFrame=0;let $screen:any=null;\n"
    "function $activityContent(){const revision=$activityTick.value;"
    "if(!$screen){const owner=$getLifeOwner();"
    "if(owner.lifecycle.currentState===$KLife.DESTROYED)return null;"
    "const "
    "screen=AndroidCurrentActivityService(()=>{$activityTick.value=++$activityFrame;});"
    "$screen=screen;const "
    "forget=owner.lifecycle.currentStateFlow.collect((state:any)=>{"
    "if(state===$KLife.DESTROYED){forget();$screen=null;screen.destroy();}});}"
    "return $screen.view();}\n"
    "export default ()=>(<window title=\"\" w={360} h={800}><div "
    "style=\"width:100%;height:100%\" "
    "onDocumentKeyDown={(event:any)=>$screen!==null&&$screen.onDocumentKeyDown(event)}>"
    "{$activityContent}</div></window>);\n";
