/* The platform owns the PendingIntent, job and widget identities. Keep their
 * descriptors in the image and resolve Android classes through Kotlin imports. */
enum { BG_COMPONENT = 1, BG_JOB = 2, BG_WIDGET = 4, BG_SLEEP = 8 };

static Text android_background_type(Parser *p, Text name, Text imported) {
  static const struct {
    Text package, name;
    int feature;
  } types[] = {
      {"android.content.", "ComponentName", BG_COMPONENT},
      {"android.app.job.", "JobInfo", BG_JOB},
      {"android.app.job.", "JobParameters", BG_JOB},
      {"android.app.job.", "JobScheduler", BG_JOB},
      {"android.app.job.", "JobService", BG_JOB},
      {"android.appwidget.", "AppWidgetManager", BG_WIDGET},
      {"android.appwidget.", "AppWidgetProvider", BG_WIDGET},
      {"android.widget.", "RemoteViews", BG_WIDGET},
      {"com.google.android.gms.location.", "ActivityRecognition", BG_SLEEP},
      {"com.google.android.gms.location.", "SleepSegmentRequest", BG_SLEEP},
      {"com.google.android.gms.location.", "SleepSegmentEvent", BG_SLEEP},
      {"com.google.android.gms.tasks.", "Tasks", BG_SLEEP},
  };

  Text path = imported ? imported : name;
  for (size_t i = 0; i < sizeof(types) / sizeof(types[0]); ++i) {
    Text package = types[i].package, simple = types[i].name;
    size_t length = strlen(package);
    if ((!strncmp(path, package, length) && !strcmp(path + length, simple)) ||
        (!imported && !strcmp(name, simple) && has(p->wildcards, package))) {
      p->background_used |= types[i].feature;
      p->alarm_used = p->android_context = p->map_used = p->broadcast_used =
          p->intent_used = 1;
      return fmt(p, "$K%s", simple);
    }
  }
  return NULL;
}

static int android_background_constructor(Text type) {
  return !strcmp(type, "$KComponentName") || !strcmp(type, "$KRemoteViews") ||
         !strcmp(type, "$KSleepSegmentRequest");
}

static const char background_common[] =
    "class $KComponentName {\n"
    "  packageName:string;className:string;\n"
    "  "
    "constructor(ctx:$KContext,target:any){this.packageName=ctx.packageName;this."
    "className=target.name;}\n"
    "}\n"
    "function $backgroundCall(host:any,message:any):any{\n"
    "  const wire=host(JSON.stringify(message));\n"
    "  const reply=wire?JSON.parse(wire):null;\n"
    "  if(!reply||reply.ok!==true){\n"
    "    const error=reply&&reply.error?reply.error:'IllegalStateException';\n"
    "    throw {$exception:error,message:reply&&reply.message?reply.message:error};\n"
    "  }\n"
    "  return reply;\n"
    "}\n";

/* Tasks.await blocks the calling Kotlin worker. Lower its containing function
 * to a generator so the ZX thread can still deliver other callbacks. */
static int background_waits(Parser look) {
  if (!lookup(look.type_imports, "Tasks") &&
      !has(look.wildcards, "com.google.android.gms.tasks.")) {
    return 0;
  }
  while (*look.token && !at(&look, "{") && !at(&look, "=")) {
    next(&look);
  }
  if (!take(&look, "{")) {
    return 0;
  }
  int depth = 1;
  while (depth && *look.token) {
    if (take(&look, "{")) {
      ++depth;
    } else if (take(&look, "}")) {
      --depth;
    } else if (take(&look, "Tasks")) {
      if (take(&look, ".") && take(&look, "await") && at(&look, "(")) {
        return android_background_type(&look, "Tasks",
                                       lookup(look.type_imports, "Tasks")) != NULL;
      }
    } else {
      next(&look);
    }
  }
  return 0;
}

static const char background_jobs[] =
    "const $jobHost=$kService('background-jobs');\n"
    "class $KJobParameters {constructor(public token:string,public jobId:number){}}\n"
    "class $KJobInfo {\n"
    "  constructor(public data:any){}\n"
    "  static Builder(id:number,component:$KComponentName){return new "
    "$KJobBuilder(id,component);}\n"
    "}\n"
    "class $KJobBuilder {\n"
    "  "
    "data:any;constructor(id:number,component:$KComponentName){this.data={id,component}"
    ";}\n"
    "  setPeriodic(interval:number){this.data.periodic=$kAlarmNumber(interval);return "
    "this;}\n"
    "  setPersisted(value:boolean){this.data.persisted=value;return this;}\n"
    "  build(){return new $KJobInfo({...this.data});}\n"
    "}\n"
    "class $KJobScheduler {\n"
    "  static readonly RESULT_SUCCESS=1;static readonly RESULT_FAILURE=0;\n"
    "  schedule(job:$KJobInfo):number{return "
    "$backgroundCall($jobHost,{op:'schedule',job:job.data}).value;}\n"
    "  cancel(id:number){$backgroundCall($jobHost,{op:'cancel',id});}\n"
    "}\n"
    "function $jobsHost(){return $backgroundCall($jobHost,{op:'scheduler'}).value?new "
    "$KJobScheduler():null;}\n";

static const char background_job_service[] =
    "class $KJobService extends $KService {\n"
    "  constructor(name:string){super(name);}\n"
    "  jobFinished(params:$KJobParameters,reschedule:boolean){\n"
    "    "
    "$backgroundCall($kServiceStop,{op:'jobFinished',component:this.$component,token:"
    "params.token,reschedule});\n"
    "  }\n"
    "}\n";

static const char background_widgets[] =
    "const $widgetHost=$kService('app-widgets');\n"
    "class $KRemoteViews {\n"
    "  actions:any[]=[];constructor(public packageName:string,public layout:number){}\n"
    "  "
    "setTextViewText(id:number,text:string){this.actions.push({op:'setTextViewText',id,"
    "text});}\n"
    "  "
    "setOnClickPendingIntent(id:number,token:$KPendingIntent){this.actions.push({op:'"
    "setOnClickPendingIntent',id,intent:token.token});}\n"
    "}\n"
    "class $KAppWidgetManager {\n"
    "  static getInstance(ctx:$KContext){return new $KAppWidgetManager();}\n"
    "  getAppWidgetIds(component:$KComponentName):number[]{return "
    "$backgroundCall($widgetHost,{op:'getAppWidgetIds',component}).value;}\n"
    "  "
    "updateAppWidget(ids:number[],views:$KRemoteViews){$backgroundCall($widgetHost,{op:"
    "'updateAppWidget',ids,views:{packageName:views.packageName,layout:views.layout,"
    "actions:views.actions}});}\n"
    "}\n";

static const char background_provider[] =
    "class $KAppWidgetProvider extends $KBroadcastReceiver {\n"
    "  onReceive(ctx:$KContext,intent:$KIntent){\n"
    "    const provider:any=this;const extra=intent.extras;const "
    "ids=extra.appWidgetIds;\n"
    "    const manager=$KAppWidgetManager.getInstance(ctx);\n"
    "    "
    "if(intent.action==='android.appwidget.action.APPWIDGET_UPDATE'||intent.action==='"
    "android.appwidget.action.APPWIDGET_RESTORED'){\n"
    "      if(!ids||ids.type!=='intArray'||!ids.value.length)return;\n"
    "      "
    "if(intent.action==='android.appwidget.action.APPWIDGET_RESTORED'&&provider."
    "onRestored&&extra.appWidgetOldIds)provider.onRestored(ctx,extra.appWidgetOldIds."
    "value,ids.value);\n"
    "      if(provider.onUpdate)provider.onUpdate(ctx,manager,ids.value);\n"
    "    }else "
    "if(intent.action==='android.appwidget.action.APPWIDGET_DELETED'&&provider."
    "onDeleted&&extra.appWidgetId)provider.onDeleted(ctx,[intent.getIntExtra('"
    "appWidgetId',0)]);\n"
    "    else "
    "if(intent.action==='android.appwidget.action.APPWIDGET_ENABLED'&&provider."
    "onEnabled)provider.onEnabled(ctx);\n"
    "    else "
    "if(intent.action==='android.appwidget.action.APPWIDGET_DISABLED'&&provider."
    "onDisabled)provider.onDisabled(ctx);\n"
    "  }\n"
    "}\n";

static const char background_sleep[] =
    "const $segments=$kService('sleep-segments');\n"
    "class $KSleepSegmentRequest {\n"
    "  static readonly SEGMENT_EVENTS_ONLY=1;static readonly "
    "CLASSIFY_EVENTS_ONLY=2;static readonly SEGMENT_AND_CLASSIFY_EVENTS=0;\n"
    "  constructor(public mode:number){}\n"
    "}\n"
    "class $KActivityRecognition {\n"
    "  static getClient(ctx:$KContext){return new $KActivityRecognition();}\n"
    "  "
    "requestSleepSegmentUpdates(intent:$KPendingIntent,request:$KSleepSegmentRequest){"
    "return "
    "$backgroundCall($segments,{op:'requestSleepSegmentUpdates',intent:intent.token,"
    "request:request.mode}).task;}\n"
    "  removeSleepSegmentUpdates(intent:$KPendingIntent){return "
    "$backgroundCall($segments,{op:'removeSleepSegmentUpdates',intent:intent.token})."
    "task;}\n"
    "}\n"
    "class $KSleepSegmentEvent {\n"
    "  static readonly STATUS_SUCCESSFUL=0;static readonly "
    "STATUS_MISSING_DATA=1;static readonly STATUS_NOT_DETECTED=2;\n"
    "  static hasEvents(intent:$KIntent):boolean{return "
    "$backgroundCall($segments,{op:'hasEvents',extras:intent.extras}).value;}\n"
    "  static extractEvents(intent:$KIntent):any[]{\n"
    "    const "
    "events=$backgroundCall($segments,{op:'extractEvents',extras:intent.extras}).value;"
    "\n"
    "    for(const event of "
    "events){event.startTimeMillis=Number(event.startTimeMillis);event.endTimeMillis="
    "Number(event.endTimeMillis);event.segmentDurationMillis=Number(event."
    "segmentDurationMillis);}\n"
    "    return events;\n"
    "  }\n"
    "}\n"
    "function* "
    "$kTaskAwait(task:string,limit:number,unit:string):Generator<any,any,any>{\n"
    "  const "
    "scales:any={NANOSECONDS:0.000001,MICROSECONDS:0.001,MILLISECONDS:1,SECONDS:1000,"
    "MINUTES:60000,HOURS:3600000,DAYS:86400000};\n"
    "  const deadline=Date.now()+limit*scales[unit];\n"
    "  while(!$backgroundCall($segments,{op:'task',task}).done){\n"
    "    const left=deadline-Date.now();\n"
    "    if(left<=0){$backgroundCall($segments,{op:'forget',task});throw "
    "{$exception:'TimeoutException',message:'Timed out waiting for Task'};}\n"
    "    try{yield* "
    "$kDelay(Math.min(left,25));}catch(e){$backgroundCall($segments,{op:'forget',task})"
    ";throw e;}\n"
    "  }\n"
    "}\n";

static Text android_background_support(Parser *p, Text body) {
  int flags = p->background_used;
  if (flags & BG_SLEEP) {
    p->jobs_used = 1;
  }
  return fmt(p, "%s%s%s%s%s%s%s", background_common,
             flags & BG_JOB ? background_jobs : "",
             (flags & BG_JOB) && p->android_services ? background_job_service : "",
             flags & BG_WIDGET ? background_widgets : "",
             (flags & BG_WIDGET) && p->android_receivers ? background_provider : "",
             flags & BG_SLEEP ? background_sleep : "", body);
}
