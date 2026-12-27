/* Keep Android paths and settings in the application host. The portable
 * image has no substitute preferences store on other platforms. */
static Text android_context_type(Parser *p, Text n) {
  if (lookup(p->source_types, n)) {
    return NULL;
  }
  Text imported = lookup(p->type_imports, n);
  Text path = imported ? imported : n;
  Text barcode = barcode_type(p, n, imported);
  if (barcode) {
    return barcode;
  }
  Text json = !strncmp(path, "org.json.", 9)                ? path + 9
              : !imported && has(p->wildcards, "org.json.") ? n
                                                            : NULL;
  if (json && (!strcmp(json, "JSONObject") || !strcmp(json, "JSONArray"))) {
    p->json_used = p->sequence_used = p->narrow = 1;
    return !strcmp(json, "JSONObject") ? "$KJSONObject" : "$KJSONArray";
  }
  Text app = !strncmp(path, "android.app.", 12)               ? path + 12
             : !imported && has(p->wildcards, "android.app.") ? n
                                                              : NULL;
  if (!strcmp(path, "android.graphics.drawable.Icon")) {
    p->notification_used = p->alarm_used = p->android_context = p->map_used =
        p->broadcast_used = p->intent_used = 1;
    return "$KNotificationIcon";
  }
  if (!strcmp(path, "android.widget.Toast") ||
      (!imported && has(p->wildcards, "android.widget.") && !strcmp(n, "Toast"))) {
    p->notification_used = p->alarm_used = p->android_context = p->map_used =
        p->broadcast_used = p->intent_used = 1;
    return "$KToast";
  }
  Text outer = lookup(p->type_imports, "Notification");
  if (!app && !strncmp(n, "Notification.", 13) && outer &&
      !strcmp(outer, "android.app.Notification")) {
    app = n;
  }
  if (app &&
      (!strcmp(app, "Notification") || !strcmp(app, "NotificationManager") ||
       !strcmp(app, "NotificationChannel") || !strcmp(app, "Notification.Builder") ||
       !strcmp(app, "Notification.Action") ||
       !strcmp(app, "Notification.Action.Builder"))) {
    p->notification_used = p->alarm_used = p->android_context = p->map_used =
        p->broadcast_used = p->intent_used = 1;
    if (!strcmp(app, "Notification.Builder")) {
      return "$KNotificationBuilder";
    }
    if (!strcmp(app, "Notification.Action")) {
      return "$KNotificationAction";
    }
    if (!strcmp(app, "Notification.Action.Builder")) {
      return "$KNotificationActionBuilder";
    }
    return fmt(p, "$K%s", app);
  }
  if ((app && !strcmp(app, "AlarmManager.AlarmClockInfo")) ||
      (!strcmp(n, "AlarmManager.AlarmClockInfo") &&
       lookup(p->type_imports, "AlarmManager") &&
       !strcmp(lookup(p->type_imports, "AlarmManager"), "android.app.AlarmManager"))) {
    p->alarm_used = p->android_context = p->map_used = p->broadcast_used =
        p->intent_used = 1;
    return "$KAlarmClockInfo";
  }
  if (app && (!strcmp(app, "AlarmManager") || !strcmp(app, "PendingIntent"))) {
    p->alarm_used = p->android_context = p->map_used = p->broadcast_used =
        p->intent_used = 1;
    return fmt(p, "$K%s", app);
  }
  Text os = !strncmp(path, "android.os.", 11)               ? path + 11
            : !imported && has(p->wildcards, "android.os.") ? n
                                                            : NULL;
  if (!strcmp(n, "PowerManager.WakeLock") && lookup(p->type_imports, "PowerManager") &&
      !strcmp(lookup(p->type_imports, "PowerManager"), "android.os.PowerManager")) {
    os = n;
  }
  if (os && (!strcmp(os, "Vibrator") || !strcmp(os, "VibrationEffect") ||
             !strcmp(os, "PowerManager") || !strcmp(os, "PowerManager.WakeLock"))) {
    p->power_used = p->alarm_used = p->android_context = p->map_used =
        p->broadcast_used = p->intent_used = 1;
    return !strcmp(os, "PowerManager.WakeLock") ? "$KWakeLock" : fmt(p, "$K%s", os);
  }
  Text hardware = !strncmp(path, "android.hardware.", 17)               ? path + 17
                  : !imported && has(p->wildcards, "android.hardware.") ? n
                                                                        : NULL;
  if (hardware &&
      (!strcmp(hardware, "SensorManager") || !strcmp(hardware, "Sensor") ||
       !strcmp(hardware, "SensorEvent") || !strcmp(hardware, "SensorEventListener"))) {
    p->sensors_used = p->alarm_used = p->android_context = p->map_used =
        p->broadcast_used = p->intent_used = 1;
    return fmt(p, "$K%s", hardware);
  }
  Text le = !strncmp(path, "android.bluetooth.le.", 21)               ? path + 21
            : !imported && has(p->wildcards, "android.bluetooth.le.") ? n
                                                                      : NULL;
  if ((le && (!strcmp(le, "BluetoothLeScanner") || !strcmp(le, "ScanRecord") ||
              !strcmp(le, "ScanResult") || !strcmp(le, "ScanFilter") ||
              !strcmp(le, "ScanSettings") || !strcmp(le, "ScanCallback"))) ||
      (os && !strcmp(os, "ParcelUuid"))) {
    p->ble_used = p->gatt_used = p->android_context = p->map_used = 1;
    p->uuid_used |= 1;
    return fmt(p, "$K%s", os && !strcmp(os, "ParcelUuid") ? os : le);
  }
  Text bluetooth = android_bluetooth_type(p, n, path, imported != NULL);
  if (bluetooth) {
    return bluetooth;
  }
  Text pcm = android_pcm_type(p, n, path, imported != NULL);
  if (pcm) {
    return pcm;
  }
  if (!strcmp(path, "android.app.Service") ||
      (!imported && !strcmp(n, "Service") && has(p->wildcards, "android.app."))) {
    p->android_context = p->map_used = p->intent_used = p->broadcast_used = 1;
    return "$KService";
  }
  if (!strcmp(path, "android.content.BroadcastReceiver") ||
      (!imported && !strcmp(n, "BroadcastReceiver") &&
       has(p->wildcards, "android.content."))) {
    p->android_context = p->map_used = p->intent_used = 1;
    return "$KBroadcastReceiver";
  }
  if (!strcmp(path, "android.content.Intent") || !strcmp(n, "$KIntent") ||
      (!imported && !strcmp(n, "Intent") && has(p->wildcards, "android.content."))) {
    p->intent_used = 1;
    return "$KIntent";
  }
  if (!strcmp(path, "java.io.File") || !strcmp(path, "java.io.RandomAccessFile") ||
      !strcmp(n, "$KFile") ||
      (!imported && (!strcmp(n, "File") || !strcmp(n, "RandomAccessFile")) &&
       has(p->wildcards, "java.io."))) {
    p->files_used = p->android_context = p->map_used = p->sequence_used = 1;
    return !strcmp(path, "java.io.RandomAccessFile") ||
                   !strcmp(path, "RandomAccessFile")
               ? "$KRandomAccessFile"
               : "$KFile";
  }
  Text result = NULL;
  if (!strcmp(n, "$KService") || !strcmp(n, "$KApplication") ||
      !strcmp(n, "$KContext") || !strcmp(n, "$KPreferences")) {
    return n;
  }
  if (!strcmp(path, "android.content.Context") ||
      (!imported && !strcmp(n, "Context") && has(p->wildcards, "android.content."))) {
    result = "$KContext";
  } else if (!strcmp(path, "android.app.Application") ||
             (!imported && !strcmp(n, "Application") &&
              has(p->wildcards, "android.app."))) {
    result = "$KApplication";
  } else if (!strcmp(path, "android.content.SharedPreferences") ||
             (!imported && !strcmp(n, "SharedPreferences") &&
              has(p->wildcards, "android.content."))) {
    result = "$KPreferences";
  } else if (!strcmp(path, "android.content.SharedPreferences.Editor") ||
             (!strcmp(n, "SharedPreferences.Editor") &&
              (has(p->wildcards, "android.content.") ||
               (lookup(p->type_imports, "SharedPreferences") &&
                !strcmp(lookup(p->type_imports, "SharedPreferences"),
                        "android.content.SharedPreferences"))))) {
    result = "$KEditor";
  }
  if (result) {
    p->android_context = p->map_used = 1;
  }
  return result;
}

static void bind_android_receiver(Parser *p, Text owner, Name **scope, Text receiver) {
  static Text const context[] = {"getSharedPreferences",
                                 "getDatabasePath",
                                 "applicationContext",
                                 "packageName",
                                 "sendBroadcast",
                                 "getSystemService",
                                 "checkSelfPermission",
                                 "startService",
                                 "startForegroundService",
                                 "stopService",
                                 NULL};
  static Text const prefs[] = {"getFloat",  "getInt",     "getLong",
                               "getString", "getBoolean", "getStringSet",
                               "all",       "edit",       NULL};
  Text type = android_context_type(p, owner);
  if (!type) {
    return;
  }
  if (!strcmp(type, "$KFile")) {
    static Text const members[] = {
        "exists",      "listFiles", "resolve",    "name",   "nameWithoutExtension",
        "extension",   "length",    "parentFile", "path",   "isDirectory",
        "inputStream", "readText",  "useLines",   "delete", "mkdirs",
        "appendText",  "writeText", NULL};
    for (int i = 0; members[i]; i++) {
      bind_name(p, scope, members[i]);
      (*scope)->access = fmt(p, "%s.%s", receiver, members[i]);
    }
    return;
  }
  int app = !strcmp(type, "$KContext") || !strcmp(type, "$KApplication") ||
            !strcmp(type, "$KService");
  if (!app && strcmp(type, "$KPreferences")) {
    return;
  }
  Text const *names = app ? context : prefs;
  for (int i = 0; names[i]; ++i) {
    bind_name(p, scope, names[i]);
    (*scope)->access = fmt(p, "%s.%s", receiver, names[i]);
  }
  if (!strcmp(type, "$KService")) {
    bind_name(p, scope, "javaClass");
    (*scope)->access = fmt(p, "%s.javaClass", receiver);
  }
  if (app) {
    bind_name(p, scope, "MODE_PRIVATE");
    (*scope)->access = "$KContext.MODE_PRIVATE";
  }
}

static const char android_context_support[] =
    "import {service as $kService} from 'ziran';\n"
    "const $kStorage=$kService('private-storage');\n"
    "function $kRequest(preferences:any):any{"
    "const wire=$kStorage(JSON.stringify({preferences}));"
    "const reply=wire?JSON.parse(wire):null;"
    "if(!reply||reply.ok!==true)throw {$exception:'IllegalStateException',"
    "message:'Android private storage unavailable'};return reply;}\n"
    "function $kNumber(type:string,value:number):any{"
    "if(type==='long'&&!Number.isSafeInteger(value))throw new Error('Inexact "
    "preference long');"
    "return {type,value:String(value)};}\n"
    "class $KEditor{file:string;clearFirst=false;changes:any={};"
    "constructor(file:string){this.file=file;}"
    "clear(){this.clearFirst=true;return this;}"
    "remove(key:string){this.changes[key]=null;return this;}"
    "putBoolean(key:string,value:boolean){this.changes[key]=value;return this;}"
    "putString(key:string,value:string|null){this.changes[key]=value;return this;}"
    "putStringSet(key:string,value:any){this.changes[key]=value===null?null:[...value];"
    "return this;}"
    "putLong(key:string,value:number){this.changes[key]=$kNumber('long',value);return "
    "this;}"
    "putInt(key:string,value:number){this.changes[key]=$kNumber('int',value);return "
    "this;}"
    "putFloat(key:string,value:number){this.changes[key]=$kNumber('float',Math.fround("
    "value));return this;}"
    "save(op:string):any{const result=$kRequest({file:this.file,mode:0,op,"
    "clear:this.clearFirst,values:this.changes});this.clearFirst=false;this.changes={};"
    "return result;}"
    "apply(){this.save('apply');}commit():boolean{return "
    "this.save('commit').committed===true;}}\n"
    "function $kDecode(raw:any):any{if(Array.isArray(raw))return $kSet(raw);"
    "if(typeof raw==='boolean'||typeof raw==='string')return raw;"
    "if(raw.type==='int')return Number(raw.value);"
    "if(raw.type==='float')return Math.fround(Number(raw.value));"
    "if(raw.type==='long'&&Number.isSafeInteger(Number(raw.value)))return "
    "Number(raw.value);"
    "throw new Error('Unsupported or inexact Android preference');}\n"
    "class $KPreferences{file:string;constructor(file:string){this.file=file;}"
    "raw():any{return $kRequest({file:this.file,mode:0,op:'all'}).values;}"
    "get all():$KMap<string,any>{const values=this.raw();const out=new "
    "$KMap<string,any>([],false);"
    "for(const key of Object.keys(values))out.put(key,$kDecode(values[key]));return "
    "out;}"
    "includes(key:string):boolean{return Object.keys(this.raw()).includes(key);}"
    "read(key:string,type:string,def:any):any{const values=this.raw();"
    "if(!Object.keys(values).includes(key))return def;const raw=values[key];"
    "const actual=Array.isArray(raw)?'set':typeof raw==='object'?raw.type:typeof raw;"
    "if(type!==actual)throw {$exception:'ClassCastException',message:'Wrong preference "
    "type'};"
    "return $kDecode(raw);}"
    "getString(k:string,d:any):string|null{return this.read(k,'string',d);}"
    "getStringSet(k:string,d:any):any{return this.read(k,'set',d);}"
    "getInt(k:string,d:number):number{return this.read(k,'int',d);}"
    "getLong(k:string,d:number):number{return this.read(k,'long',d);}"
    "getFloat(k:string,d:number):number{return this.read(k,'float',d);}"
    "getBoolean(k:string,d:boolean):boolean{return this.read(k,'boolean',d);}"
    "edit(){return new $KEditor(this.file);}}\n"
    "class $KContext{static readonly MODE_PRIVATE=0;";

static const char android_context_members[] =
    "get applicationContext():$KContext{return this;}"
    "get packageName():string{return $kRequest({op:'packageName'}).packageName;}"
    "getSharedPreferences(file:string,mode:number){if(mode!==0)throw "
    "{$exception:'SecurityException',message:'Expected MODE_PRIVATE'};return new "
    "$KPreferences(file);}"
    "getDatabasePath(name:string){const "
    "result=$kRequest({file:name,mode:0,op:'databasePath'});"
    "return {name:result.name,parent:result.parent};}}\n"
    "class $KApplication extends $KContext{onCreate(){}}\n";

static const char android_intent_support[] =
    "class $KIntent {\n"
    "action:string|null;\n"
    "packageName:string|null=null;\n"
    "extras:any=Object.create(null);\n"
    "component:any=null;\n"
    "constructor(source:any=null,target:any=undefined){\n"
    "if(target===undefined&&(source===null||typeof "
    "source==='string')){this.action=source;return;}\n"
    "if(!source||!target||typeof target.name!=='string'||!target.name)throw "
    "{$exception:'IllegalArgumentException',message:'Invalid intent component'};\n"
    "const pkg=source.packageName;\n"
    "if(typeof pkg!=='string'||!pkg)throw "
    "{$exception:'IllegalArgumentException',message:'Missing context package'};\n"
    "this.action=null;this.component={packageName:pkg,className:target.name};\n"
    "}\n"
    "setAction(action:string|null){this.action=action;return this;}\n"
    "setPackage(name:string|null){this.packageName=name;return this;}\n"
    "objects:any=Object.create(null);data:$AndroidUri|null=null;\n"
    "get dataString(){return this.data===null?null:this.data.toString();}\n"
    "setData(uri:$AndroidUri|null){this.data=uri;return this;}\n"
    "putExtra(key:string,value:any,wide:boolean=false){\n"
    "if(typeof value==='number'){\n"
    "if(!Number.isSafeInteger(value)||(!wide&&(value>2147483647||value< "
    "-2147483648)))\n"
    "throw {$exception:'IllegalArgumentException',message:'Inexact intent extra'};\n"
    "delete "
    "this.objects[key];this.extras[key]={type:wide?'long':'int',value:String(value)};\n"
    "}else if(typeof value==='boolean'||typeof value==='string'){\n"
    "delete this.objects[key];this.extras[key]={type:typeof value,value};\n"
    "}else if(value&&value.$serializable===true&&typeof "
    "value.$intentData==='function'){\n"
    "const "
    "data=value.$intentData();$kIntentData(data.className,data.values,false);this."
    "objects[key]=value;\n"
    "this.extras[key]={type:'data',value:data};\n"
    "}else throw {$exception:'IllegalArgumentException',message:'Unsupported intent "
    "extra'};\n"
    "return this;\n"
    "}\n"
    "hasExtra(key:string):boolean{return Object.keys(this.extras).includes(key);}\n"
    "removeExtra(key:string){delete this.extras[key];delete this.objects[key];}\n"
    "getSerializableExtra(key:string):any{\n"
    "if(!this.hasExtra(key))return null;const e=this.extras[key];\n"
    "if(e.type==='data'){if(!this.objects[key])this.objects[key]=$kIntentData(e.value."
    "className,e.value.values);return this.objects[key];}\n"
    "if(e.type==='long')return this.getLongExtra(key,0);\n"
    "if(e.type==='int')return this.getIntExtra(key,0);return e.value;}\n"
    "getStringExtra(key:string):string|null{return "
    "this.hasExtra(key)&&this.extras[key].type==='string'?this.extras[key].value:null;}"
    "\n"
    "getBooleanExtra(key:string,def:boolean):boolean{return "
    "this.hasExtra(key)&&this.extras[key].type==='boolean'?this.extras[key].value:def;}"
    "\n"
    "getIntExtra(key:string,def:number):number{return "
    "this.hasExtra(key)&&this.extras[key].type==='int'?Number(this.extras[key].value):"
    "def;}\n"
    "getLongExtra(key:string,def:number):number{\n"
    "if(!this.hasExtra(key)||this.extras[key].type!=='long')return def;\n"
    "const value=Number(this.extras[key].value);\n"
    "if(!Number.isSafeInteger(value))throw {$exception:'IllegalArgumentException',"
    "message:'Inexact long extra'};\n"
    "return value;}\n"
    "}\n";

static const char android_broadcast_support[] =
    "const $kBroadcast=$kService('broadcasts');\n"
    "function $kSend(intent:$KIntent){\n"
    "if(!intent.component&&(!intent.packageName||!intent.action))throw "
    "{$exception:'IllegalArgumentException',message:'Expected an explicit package and "
    "action'};\n"
    "const "
    "wire=$kBroadcast(JSON.stringify({action:intent.action,packageName:intent."
    "packageName,component:intent.component||undefined,data:intent.dataString,extras:"
    "intent.extras}));\n"
    "const reply=wire?JSON.parse(wire):null;\n"
    "if(!reply||reply.ok!==true){\n"
    "if(reply&&(reply.error==='SecurityException'||reply.error==='"
    "IllegalArgumentException'))throw {$exception:reply.error,message:reply.error};\n"
    "throw {$exception:'IllegalStateException',message:'Android broadcasts "
    "unavailable'};\n"
    "}\n"
    "}\n";
