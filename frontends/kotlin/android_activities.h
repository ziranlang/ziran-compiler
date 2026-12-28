/* Keep source evaluation order for named arguments. The Android host owns the
 * current window, appearance flags and the application of system insets. */
static Text android_edge_to_edge(Parser *p, Text n, Text owner) {
  if (!p->activity_receiver || !at(p, "(") ||
      (owner ? strcmp(owner, "androidx.activity.enableEdgeToEdge")
             : strcmp(n, "enableEdgeToEdge") ||
                   !has(p->wildcards, "androidx.activity.") || has(p->results, n))) {
    return NULL;
  }
  need(p, "(");
  static const char *const names[] = {"statusBarStyle", "navigationBarStyle"};
  Text options = "";
  unsigned used = 0, index = 0;
  while (!take(p, ")")) {
    Parser named = *p;
    Text key = name(&named);
    if (take(&named, "=")) {
      *p = named;
      for (index = 0; index < 2 && strcmp(key, names[index]); index++) {
      }
    }
    if (index >= 2 || (used & (1u << index))) {
      source_error(p->src, p->start, "unexpected or duplicate system bar style");
    }
    used |= 1u << index;
    Text style = name(p);
    Text imported = lookup(p->type_imports, style);
    if (!strcmp(style, "androidx") && !imported && !lookup(p->source_types, style)) {
      need(p, ".");
      need(p, "activity");
      need(p, ".");
      need(p, "SystemBarStyle");
    } else if (lookup(p->source_types, style) ||
               (imported ? strcmp(imported, "androidx.activity.SystemBarStyle")
                         : strcmp(style, "SystemBarStyle") ||
                               !has(p->wildcards, "androidx.activity."))) {
      source_error(p->src, p->start, "expected AndroidX SystemBarStyle.dark");
    }
    need(p, ".");
    need(p, "dark");
    need(p, "(");
    Parser scrim = *p;
    if (take(&scrim, "scrim") && take(&scrim, "=")) {
      *p = scrim;
    }
    Text color = expr(p, 0);
    take(p, ",");
    need(p, ")");
    options = fmt(p, "%s,%s:%s", options, names[index++], color);
    if (!take(p, ",")) {
      need(p, ")");
      break;
    }
  }
  if (used != 3) {
    source_error(p->src, p->start,
                 "enableEdgeToEdge requires explicit status and navigation bar styles");
  }
  p->activity_result_used = p->android_uri = 1;
  return fmt(p, "$activityCall({op:'darkSystemBars'%s})", options);
}

/* Each window owns its composition. The host provides invalidation and finish
 * callbacks and retains the returned handle until that window is destroyed. */
static Text android_activity_support(Parser *p) {
  Text cases = "";
  for (Binding *b = p->android_activities; b; b = b->next) {
    cases = fmt(p, "%sif(name==='%s')activity=new %s();\n", cases, b->name, b->value);
  }
  Text enums = "", constants = "";
  for (Binding *b = p->enum_classes; b; b = b->next) {
    enums = fmt(p, "%sif(value instanceof %s)return {constant:value.name,of:'%s'};\n",
                enums, b->value, b->name);
    constants = fmt(p,
                    "%sif(value.of==='%s')return "
                    "%s.entries.find((item:any)=>item.name===value.constant)??null;\n",
                    constants, b->name, b->value);
  }
  return fmt(
      p,
      "import {createComposition as $create,composeView as $view,disposeComposition as "
      "$dispose,"
      "setFontScale as $setFontScale,saveComposition as $saveRoot,restoreComposition "
      "as $restoreRoot} from "
      "'ziran/ui/composition';\n"
      "function $activityInput(wire:any){const value=new "
      "$KIntent(wire.action===undefined?null:wire.action);"
      "value.component=wire.component;value.packageName=wire.packageName??null;value."
      "flags=wire.flags??0;"
      "if(wire.extras)value.extras=wire.extras;if(typeof "
      "wire.data==='string')value.data=$AndroidUri.parse(wire.data);return value;}\n"
      /* Android writes saved values down, so they cross as plain data. The result is
       * undefined for a value that has no such form. */
      "function $saveValue(value:any):any{"
      "if(Array.isArray(value)){const from:any=value;"
      "const items:any[]=from.map((item:any)=>$saveItem(item));"
      "if(items.includes(undefined))return undefined;return "
      "{items,kind:from.$kotlinList===true"
      "?'list':from.$kotlinSet===true?'set':'array'};}"
      "if(value instanceof $AndroidUri)return {uri:value.toString()};"
      "if(typeof value==='object'&&typeof value.$intentData==='function')"
      "return {data:value.$intentData()};\n%sreturn undefined;}\n"
      "function $saveItem(value:any):any{return value===null||typeof "
      "value!=='object'?value:$saveValue(value);}\n"
      "function $loadValue(value:any):any{"
      "if(value===null||typeof value!=='object')return value;"
      "if(value.items){const items:any=value.items.map((item:any)=>$loadValue(item));"
      "if(value.kind==='list')items.$kotlinList=true;"
      "if(value.kind==='set')items.$kotlinSet=true;return items;}"
      "if(typeof value.uri==='string')return $AndroidUri.parse(value.uri);"
      "\n%sreturn $kIntentData(value.data.className,value.data.values);}\n"
      "function $windowFlags(add:number,clear:number):void{"
      "const data=$kService('activity-results')(JSON.stringify({op:'windowFlags',add,"
      "clear}));const reply=data?JSON.parse(data):null;"
      "if(!reply||reply.ok!==true)throw new Error('Android window flags: '+(reply?."
      "error ?? 'unavailable'));}\n"
      "class $KComponentActivity extends $KContext{\n"
      "readonly window={addFlags(flags:number):void{$windowFlags(flags,0);},"
      "clearFlags(flags:number):void{$windowFlags(0,flags);}};\n"
      "intent!:$KIntent;isFinishing=false;$finish:any;$frame:any;$root:any=null;$"
      "fontScale=1;$saved:"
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
      "$setFontScale(this.$root,this.$fontScale);"
      "if(this.$saved){$restoreRoot(this.$root,this.$saved.composition,$loadValue);"
      "this.$saved="
      "null;}this.$frame();}\n"
      "}\n"
      "export function "
      "AndroidCurrentActivityService(frame:()=>void,saved:unknown[]|null=null):any{"
      "const call=$kService('activity-results');"
      "function request(op:string,state?:string):any{"
      "const data=call(JSON.stringify(state===undefined?{op}:{op,state}));"
      "const reply=data?JSON.parse(data):null;"
      "if(!reply||reply.ok!==true)throw new Error('Android activity '+op+': "
      "'+(reply?.error ?? 'unavailable'));"
      "return reply;}"
      "const start=request('currentIntent'),wire=start.intent;"
      "if(!wire?.component?.className)throw new Error('Missing Android activity "
      "component');"
      "const "
      "screen=AndroidActivityService(wire,frame,()=>{request('finish');},saved??("
      "typeof start.saved==='string'?JSON.parse(start.saved):null),start.fontScale);"
      "screen.keep=()=>{request('saveState',JSON.stringify(screen.save()));};"
      "screen.takeIntents=()=>{for(const input of "
      "request('newIntents').intents)screen.newIntent(input);};return screen;}\n"
      "export function "
      "AndroidActivityService(wire:any,frame:()=>void,finish:()=>void,saved:unknown[]|"
      "null=null,fontScale=1):any{\n"
      "const name=wire.component.className;let activity:any=null;\n"
      "if(!$kReceiverApp){%s}\n%s"
      "if(!activity)throw new Error('No Android activity for '+name);\n"
      "activity.intent=$activityInput(wire);activity.$frame=frame;activity.$fontScale="
      "fontScale;activity.$finish="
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
      "save:()=>{live();return "
      "activity.$root?$saveRoot(activity.$root,$saveValue):[];},"
      "destroy:()=>{if(!activity.$dead){try{activity.onDestroy();}finally{dispose();}}}"
      "};}\n",
      enums, constants,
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
    /* An effect can change state while the host builds the tree. That tree misses the
     * change, so it must ask again from a task of the next frame. */
    "function $activityChanged(drawing:any){"
    "if(drawing===true)Promise.resolve().then(()=>$activityChanged(false));"
    "else $activityTick.value=++$activityFrame;}\n"
    "function $activityContent(){const revision=$activityTick.value;"
    "if(!$screen){const owner=$getLifeOwner();"
    "if(owner.lifecycle.currentState===$KLife.DESTROYED)return null;"
    "const "
    "screen=AndroidCurrentActivityService($activityChanged as any);let shown=false;"
    "$screen=screen;const "
    "forget=owner.lifecycle.currentStateFlow.collect((state:any)=>{"
    "if(state===$KLife.DESTROYED){forget();$screen=null;screen.destroy();}"
    "else if(state===$KLife.RESUMED){shown=true;screen.takeIntents();}"
    /* Leaving the screen, before Android writes the state down. */
    "else if(shown)screen.keep();});}"
    "return $screen.view();}\n"
    "export default ()=>(<window title=\"\" w={360} h={800}><div "
    "style=\"width:100%;height:100%\" "
    /* A tap beside a field leaves it focused, as in Compose. */
    "scrollRules={{persistTaps:'always'}} "
    "onDocumentKeyDown={(event:any)=>$screen!==null&&$screen.onDocumentKeyDown(event)}>"
    "{$activityContent}</div></window>);\n";
