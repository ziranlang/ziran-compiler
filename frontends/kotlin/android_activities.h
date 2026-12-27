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
      "intent!:$KIntent;isFinishing=false;$finish:any;$frame:any;$root:any=null;$saved:$"
      "KBundle|null=null;$dead=false;\n"
      "get applicationContext():$KContext{return $kReceiverApp;}get "
      "application():$KApplication{return $kReceiverApp;}\n"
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
      "return {view:()=>{live();return activity.$root?$view(activity.$root)():null;},"
      "newIntent:(input:any)=>{live();activity.onNewIntent($activityInput(input));},"
      "save:()=>{live();return activity.$root?$saveRoot(activity.$root):[];},"
      "destroy:()=>{if(!activity.$dead){try{activity.onDestroy();}finally{dispose();}}}"
      "};}\n",
      p->android_application ? "throw new Error('Android Application has not started');"
                             : "AndroidApplicationService('android.app.Application');",
      cases);
}
