static Text const notification_setters[] = {"addAction",
                                            "setContentIntent",
                                            "setFullScreenIntent",
                                            "setSmallIcon",
                                            "setContentTitle",
                                            "setContentText",
                                            "setCategory",
                                            "setOngoing",
                                            "setAutoCancel",
                                            "setVisibility",
                                            "setOnlyAlertOnce",
                                            "setTimeoutAfter",
                                            "setWhen",
                                            "setUsesChronometer",
                                            "setChronometerCountDown",
                                            NULL};

static int notification_setter(Text name) {
  for (int i = 0; notification_setters[i]; i++) {
    if (!strcmp(name, notification_setters[i])) {
      return 1;
    }
  }
  return 0;
}

/* Retain builder state until dispatch, keeping PendingIntent tokens in the Android
 * host. */
static const char android_notification_support[] =
    "class $KToast {\n"
    "static makeText(ctx:$KContext,text:string,duration:number){\n"
    "return {show:()=>{$kAlarmRequest({op:'toast',text,duration});}};\n"
    "}\n"
    "}\n"
    "class $KNotification {\n"
    "  data:any;\n"
    "  constructor(data:any){this.data=data;}\n"
    "}\n"
    "class $KNotificationChannel {\n"
    "  channel:string; name:string; importance:number; silent:boolean=false;\n"
    "  "
    "constructor(channel:string,name:string,importance:number){this.channel=channel;"
    "this.name=name;this.importance=importance;}\n"
    "  setSound(uri:null,attributes:null){if(uri!==null||attributes!==null)throw new "
    "Error('Expected silent channel');this.silent=true;}\n"
    "}\n"
    "class $KNotificationIcon {\n"
    "  resource:number;\n"
    "  constructor(resource:number){this.resource=resource;}\n"
    "  static createWithResource(context:$KContext,resource:number){return new "
    "$KNotificationIcon(resource);}\n"
    "}\n"
    "class $KNotificationAction {\n"
    "  title:string; intent:string; icon:$KNotificationIcon|null;\n"
    "  "
    "constructor(title:string,intent:string,icon:$KNotificationIcon|null){this.icon="
    "icon;this.title=title;this.intent=intent;}\n"
    "}\n"
    "class $KNotificationActionBuilder {\n"
    "  title:string; target:$KPendingIntent; icon:$KNotificationIcon|null;\n"
    "  "
    "constructor(icon:$KNotificationIcon|null,title:string,target:$KPendingIntent){"
    "this.icon=icon;this.title=title;this.target=target;}\n"
    "  build(){return new "
    "$KNotificationAction(this.title,this.target.token,this.icon);}\n"
    "}\n"
    "class $KNotificationBuilder {\n"
    "  data:any;\n"
    "  constructor(context:$KContext,channel:string){this.data={channel,actions:[]};}\n"
    "  addAction(action:$KNotificationAction){const "
    "entry:any={title:action.title,intent:action.intent};if(action.icon!==null)entry."
    "icon=action.icon.resource;this.data.actions.push(entry);return this;}\n"
    "  setContentIntent(intent:$KPendingIntent){this.data.content=intent.token;return "
    "this;}\n"
    "  "
    "setFullScreenIntent(intent:$KPendingIntent,high:boolean){this.data.fullScreen="
    "intent.token;this.data.highPriority=high;return this;}\n"
    "  setSmallIcon(value:number){this.data.icon=value;return this;}\n"
    "  setContentTitle(value:string){this.data.title=value;return this;}\n"
    "  setContentText(value:string){this.data.text=value;return this;}\n"
    "  setCategory(value:string){this.data.category=value;return this;}\n"
    "  setAutoCancel(value:boolean){this.data.autoCancel=value;return this;}\n"
    "  setOngoing(value:boolean){this.data.ongoing=value;return this;}\n"
    "  setVisibility(value:number){this.data.visibility=value;return this;}\n"
    "  setOnlyAlertOnce(value:boolean){this.data.onlyAlertOnce=value;return this;}\n"
    "  setTimeoutAfter(value:number){this.data.timeout=value;return this;}\n"
    "  setWhen(value:number){this.data.when=value;return this;}\n"
    "  setUsesChronometer(value:boolean){this.data.chronometer=value;return this;}\n"
    "  setChronometerCountDown(value:boolean){this.data.countDown=value;return this;}\n"
    "  build(){return new $KNotification(this.data);}\n"
    "}\n"
    "class $KNotificationManager {\n"
    "  "
    "createNotificationChannel(c:$KNotificationChannel){$kAlarmRequest({op:'channel',"
    "channel:c.channel,name:c.name,importance:c.importance,silent:c.silent});}\n"
    "  "
    "notify(tag:string|number,id:number|$KNotification,notice?:$KNotification){"
    "if(typeof tag==='number'&&id instanceof $KNotification&&notice===undefined)"
    "return $kAlarmRequest({op:'notify',id:tag,notice:id.data});"
    "if(typeof tag!=='string'||typeof id!=='number'||!notice)"
    "throw new Error('Invalid NotificationManager.notify arguments');"
    "$kAlarmRequest({op:'notify',tag,id,notice:notice.data});}\n"
    "cancel(tag:string|number,id?:number){"
    "if(typeof tag==='number'&&id===undefined)"
    "return $kAlarmRequest({op:'cancelNotification',id:tag});"
    "if(typeof tag!=='string'||typeof id!=='number')"
    "throw new Error('Invalid NotificationManager.cancel arguments');"
    "$kAlarmRequest({op:'cancelNotification',tag,id});}\n"
    "}\n"
    "const $kNotifications=new $KNotificationManager();\n";
