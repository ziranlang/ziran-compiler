#include "zip_streams.h"

/* Keep Android paths and settings in the application host. The portable
 * image has no substitute preferences store on other platforms. */
static Text android_context_type(Parser *p, Text n) {
  if (lookup(p->source_types, n)) {
    return NULL;
  }
  Text imported = lookup(p->type_imports, n);
  Text zip = kotlin_zip_type(p, n, imported);
  if (zip) {
    return zip;
  }
  Text path = imported ? imported : n;
  if (!strcmp(path, "android.location.LocationManager") ||
      (!imported && !strcmp(n, "LocationManager") &&
       has(p->wildcards, "android.location."))) {
    use_location(p);
    return "$KLocationManager";
  }
  if (!strcmp(path, "android.os.Bundle") ||
      (!imported && !strcmp(n, "Bundle") && has(p->wildcards, "android.os."))) {
    p->android_context = p->map_used = 1;
    return "$KBundle";
  }
  Text health = health_type(p, n, imported);
  if (health) {
    return health;
  }
  Text background = android_background_type(p, n, imported);
  if (background) {
    return background;
  }
  Text camera = camera_type(p, n, imported);
  if (camera) {
    return camera;
  }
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
  Text pm = !strncmp(path, "android.content.pm.", 19)               ? path + 19
            : !imported && has(p->wildcards, "android.content.pm.") ? n
                                                                    : NULL;
  if (pm && (!strcmp(pm, "ShortcutManager") || !strcmp(pm, "ShortcutInfo") ||
             !strcmp(pm, "ShortcutInfo.Builder"))) {
    p->shortcut_used = p->equality_used = p->alarm_used = p->android_context =
        p->map_used = p->broadcast_used = p->intent_used = 1;
    return !strcmp(pm, "ShortcutInfo.Builder") ? "$KShortcutBuilder"
                                               : fmt(p, "$K%s", pm);
  }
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
  if (app && (!strcmp(app, "TimePickerDialog") || !strcmp(app, "DatePickerDialog"))) {
    p->picker_used = p->jobs_used = p->activity_result_used = p->android_uri = 1;
    p->android_context = p->map_used = p->broadcast_used = p->intent_used = 1;
    return fmt(p, "$K%s", app);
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
  if (!strcmp(path, "android.content.ContentResolver") ||
      !strcmp(path, "android.database.Cursor")) {
    p->content_access_used = p->android_context = p->map_used = p->sequence_used =
        p->android_uri = 1;
    return !strcmp(path, "android.content.ContentResolver") ? "$KContentResolver"
                                                            : "$KDocumentCursor";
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
  static Text const context[] = {"getSharedPreferences", "getDatabasePath",
                                 "applicationContext",   "packageManager",
                                 "packageName",          "contentResolver",
                                 "startActivity",        "sendBroadcast",
                                 "getSystemService",     "checkSelfPermission",
                                 "startService",         "startForegroundService",
                                 "stopService",          NULL};
  static Text const prefs[] = {"getFloat",
                               "getInt",
                               "getLong",
                               "getString",
                               "getBoolean",
                               "getStringSet",
                               "all",
                               "edit",
                               "registerOnSharedPreferenceChangeListener",
                               "unregisterOnSharedPreferenceChangeListener",
                               NULL};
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

static const char content_access_support[] =
    "const $contentHost=$kService('content-access');\n"
    "function $content(request:any):any {\n"
    "  const wire=$contentHost(JSON.stringify(request));\n"
    "  const reply=wire?JSON.parse(wire):null;\n"
    "  if(!reply||reply.ok!==true){\n"
    "    const name=reply&&reply.error?reply.error:'IllegalStateException';\n"
    "    throw {$exception:name,message:name};\n"
    "  }\n"
    "  return reply.value;\n"
    "}\n"
    "class $KDocumentResource {\n"
    "  id:number;\n"
    "  constructor(id:number){this.id=id;}\n"
    "  close(){if(this.id!==0){const "
    "id=this.id;this.id=0;$content({op:'close',id});}}\n"
    "}\n"
    "class $KDocumentCursor extends $KDocumentResource {\n"
    "  moveToFirst():boolean{return $content({op:'first',id:this.id});}\n"
    "  moveToNext():boolean{return $content({op:'next',id:this.id});}\n"
    "  getString(column:number):string|null{return "
    "$content({op:'string',column,id:this.id});}\n"
    "  getInt(column:number):number{return $content({op:'int',column,id:this.id});}\n"
    "  getLong(column:number):number{\n"
    "    const n=Number($content({op:'long',column,id:this.id}));\n"
    "    if(!Number.isSafeInteger(n))throw "
    "{$exception:'ArithmeticException',message:'Inexact cursor Long'};\n"
    "    return n;\n"
    "  }\n"
    "}\n"
    "class $KDocumentZipInput {\n"
    "  source:$KDocumentInput;\n"
    "  constructor(source:$KDocumentInput){\n"
    "    $content({op:'zip',id:source.id});this.source=source;\n"
    "  }\n"
    "  get nextEntry():{name:string}|null{\n"
    "    const name=$content({op:'nextEntry',id:this.source.id});\n"
    "    return name===null?null:{name};\n"
    "  }\n"
    "  read(buffer?:number[],offset:number=0,length?:number):number{\n"
    "    return this.source.read(buffer,offset,length);\n"
    "  }\n"
    "  close(){this.source.close();}\n"
    "  bufferedReader(){return this.source.bufferedReader();}\n"
    "}\n"
    "class $KDocumentInput extends $KDocumentResource {\n"
    "  $openZip(){return new $KDocumentZipInput(this); }\n"
    "  buffered(){ $content({op:'buffered',id:this.id});return this; }\n"
    "  mark(limit:number){ $content({op:'mark',id:this.id,limit}); }\n"
    "  reset(){ $content({op:'reset',id:this.id}); }\n"
    "  read(buffer?:number[],offset:number=0,length?:number):number{\n"
    "    if(buffer===undefined)return $content({op:'readByte',id:this.id});\n"
    "    const size=length===undefined?buffer.length:length;\n"
    "    if(buffer!==undefined&&(offset<0||size<0||offset+size>buffer.length))throw "
    "{$exception:'IndexOutOfBoundsException'};\n"
    "    const bytes=$content({op:'read',id:this.id,length:Math.min(size,8192)});\n"
    "    if(bytes===null)return -1;\n"
    "    for(let i=0;i<bytes.length;i++)buffer[offset+i]=bytes[i];\n"
    "    return bytes.length;\n"
    "  }\n"
    "  bufferedReader(){\n"
    "    const id=this.id;$content({op:'reader',id});this.id=0;return new "
    "$KDocumentReader(id);\n"
    "  }\n"
    "}\n"
    "class $KDocumentReader extends $KDocumentResource {\n"
    "  units:number[]=[];pos=0;eof=false;\n"
    "  read():number{\n"
    "    if(this.id===0)throw {$exception:'IOException'};\n"
    "    if(this.pos===this.units.length){\n"
    "      if(this.eof)return -1;\n"
    "      this.units=$content({op:'characters',id:this.id});this.pos=0;\n"
    "      if(this.units.length===0){this.eof=true;return -1;}\n"
    "    }\n"
    "    return this.units[this.pos++];\n"
    "  }\n"
    "  readLine():string|null{\n"
    "    const chars:string[]=[];\n"
    "    while(true){\n"
    "      const c=this.read();\n"
    "      if(c===-1)return chars.length===0?null:chars.join('');\n"
    "      if(c===10)return chars.join('');\n"
    "      if(c===13){\n"
    "        const next=this.read();\n"
    "        if(next!==10&&next!==-1)this.pos--;\n"
    "        return chars.join('');\n"
    "      }\n"
    "      chars.push(String.fromCharCode(c));\n"
    "    }\n"
    "  }\n"
    "  lineSequence():any {\n"
    "    const reader=this;\n"
    "    function* lines():Generator<any,any,any>{while(true){const "
    "line=reader.readLine();if(line===null)return;yield line;}}\n"
    "    return new $SequenceIterator(lines()).asSequence();\n"
    "  }\n"
    "}\n"
    "class $KDocumentOutput extends $KDocumentResource {\n"
    "  bufferedWriter(){ $content({op:'writer',id:this.id});return this; }\n"
    "  append(text:string){$content({op:'write',id:this.id,text});return this;}\n"
    "  appendLine(text:string=''){return this.append(text+'\\n');}\n"
    "  write(value:any,offset:number=0,length?:number){\n"
    "    if(typeof "
    "value==='string'){this.append(value.substring(offset,length===undefined?value."
    "length:offset+length));return;}\n"
    "    const bytes=typeof value==='number'?[value&255]:value;\n"
    "    const size=length===undefined?bytes.length:length;\n"
    "    if(offset<0||size<0||offset+size>bytes.length)throw "
    "{$exception:'IndexOutOfBoundsException'};\n"
    "    for(let "
    "i=offset;i<offset+size;i+=8192)$content({op:'writeBytes',id:this.id,bytes:bytes."
    "slice(i,Math.min(i+8192,offset+size))});\n"
    "  }\n"
    "  flush(){$content({op:'flush',id:this.id});}\n"
    "}\n"
    "class $KContentResolver {\n"
    "  get persistedUriPermissions():any[]{\n"
    "    const values=$content({op:'grants'});\n"
    "    for(const grant of values)grant.uri=$AndroidUri.parse(grant.uri);\n"
    "    return values;\n"
    "  }\n"
    "  "
    "takePersistableUriPermission(uri:$AndroidUri,flags:number){$content({op:'take',"
    "uri:uri.toString(),flags});}\n"
    "  "
    "releasePersistableUriPermission(uri:$AndroidUri,flags:number){$content({op:'"
    "release',uri:uri.toString(),flags});}\n"
    "  openInputStream(uri:$AndroidUri):$KDocumentInput|null{\n"
    "    const id=$content({op:'input',uri:uri.toString()});return id===null?null:new "
    "$KDocumentInput(id);\n"
    "  }\n"
    "  openOutputStream(uri:$AndroidUri,mode:string='w'):$KDocumentOutput|null{\n"
    "    const id=$content({op:'output',mode,uri:uri.toString()});return "
    "id===null?null:new $KDocumentOutput(id);\n"
    "  }\n"
    "  "
    "query(uri:$AndroidUri,columns:string[]|null,selection:string|null,args:string[]|"
    "null,order:string|null):$KDocumentCursor|null{\n"
    "    const "
    "id=$content({op:'query',uri:uri.toString(),columns,selection,args,order});\n"
    "    return id===null?null:new $KDocumentCursor(id);\n"
    "  }\n"
    "}\n"
    "const $kResolver=new $KContentResolver();\n"
    "class $KDocumentsContract {\n"
    "  static getTreeDocumentId(uri:$AndroidUri):string{return "
    "$content({op:'treeId',uri:uri.toString()});}\n"
    "  static "
    "buildDocumentUriUsingTree(uri:$AndroidUri,documentId:string):$AndroidUri{\n"
    "    return "
    "$AndroidUri.parse($content({op:'treeDocument',uri:uri.toString(),documentId}));\n"
    "  }\n"
    "  static "
    "createDocument(resolver:$KContentResolver,parent:$AndroidUri,mimeType:string,name:"
    "string):$AndroidUri|null{\n"
    "    const raw=$content({op:'create',uri:parent.toString(),mimeType,name});\n"
    "    return raw===null?null:$AndroidUri.parse(raw);\n"
    "  }\n"
    "}\n";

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
    /* Compare the provider's typed values without losing long precision. Android
     * serializes a StringSet in arbitrary order. */
    "function $kSamePreference(a:any,b:any):boolean{\n"
    "  if(a===b)return true;if(a==null||b==null)return false;\n"
    "  if(Array.isArray(a)){\n"
    "    if(!Array.isArray(b)||a.length!==b.length)return false;\n"
    "    for(const item of a)if(!b.includes(item))return false;return true;\n"
    "  }\n"
    "  return typeof a==='object'&&typeof b==='object'&&!Array.isArray(b)&&"
    "a.type===b.type&&a.value===b.value;\n"
    "}\n"
    "class $KEditor{prefs:$KPreferences;clearFirst=false;changes:any={};"
    "constructor(prefs:$KPreferences){this.prefs=prefs;}"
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
    "save(op:string):any{\n"
    "  const prefs=this.prefs;\n"
    "  const before=prefs.listeners.length?prefs.raw():null;\n"
    "  const result=$kRequest({file:prefs.file,mode:0,op,"
    "clear:this.clearFirst,values:this.changes});\n"
    "  this.clearFirst=false;this.changes={};\n"
    "  if(before!==null)prefs.notifyChanges(before);\n"
    "  return result;\n"
    "}\n"
    "apply(){this.save('apply');}commit():boolean{return "
    "this.save('commit').committed===true;}}\n"
    "function $kDecode(raw:any):any{if(Array.isArray(raw))return $kSet(raw);"
    "if(typeof raw==='boolean'||typeof raw==='string')return raw;"
    "if(raw.type==='int')return Number(raw.value);"
    "if(raw.type==='float')return Math.fround(Number(raw.value));"
    "if(raw.type==='long'&&Number.isSafeInteger(Number(raw.value)))return "
    "Number(raw.value);"
    "throw new Error('Unsupported or inexact Android preference');}\n"
    "const $kPreferenceFiles=new Map<string,$KPreferences>();\n"
    "class $KPreferences{file:string;constructor(file:string){this.file=file;}\n"
    "static OnSharedPreferenceChangeListener(fn:any){return fn;}\n"
    "listeners:any[]=[];\n"
    "registerOnSharedPreferenceChangeListener(fn:any){\n"
    "  if(!this.listeners.includes(fn))this.listeners.push(fn);\n"
    "}\n"
    "unregisterOnSharedPreferenceChangeListener(fn:any){\n"
    "  const i=this.listeners.indexOf(fn);if(i>=0)this.listeners.splice(i,1);\n"
    "}\n"
    "notifyChanges(before:any){\n"
    "  const after=this.raw();const keys=Object.keys(after);\n"
    "  const listeners=this.listeners.slice();\n"
    "  for(const key of Object.keys(before))if(after[key]==null)keys.push(key);\n"
    "  for(const key of keys){\n"
    "    if($kSamePreference(before[key],after[key]))continue;\n"
    "    for(const listener of listeners)listener(this,key);\n"
    "  }\n"
    "}\n"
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
    "edit(){return new $KEditor(this);}}\n"
    "class $KBundle{constructor(public composition:unknown[]){}}\n"
    "class $KContext{static readonly MODE_PRIVATE=0;";

static const char android_context_members[] =
    "get applicationContext():$KContext{return this;}"
    "get packageName():string{return $kRequest({op:'packageName'}).packageName;}"
    "getSharedPreferences(file:string,mode:number){if(mode!==0)throw "
    "{$exception:'SecurityException',message:'Expected MODE_PRIVATE'};"
    "if(!$kPreferenceFiles.has(file))$kPreferenceFiles.set(file,new "
    "$KPreferences(file));"
    "return $kPreferenceFiles.get(file)!;}"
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
    "setFlags(flags:number){this.flags=flags;return this;}\n"
    "addFlags(flags:number){this.flags|=flags;return this;}\n"
    "mimeTypes:string[]=[];flags:number=0;\n"
    "getParcelableExtra(key:string):$AndroidUri|null{return "
    "this.hasExtra(key)&&this.extras[key].type==='uri'?$AndroidUri.parse(this.extras["
    "key].value):null;}\n"
    "objects:any=Object.create(null);data:$AndroidUri|null=null;\n"
    "get dataString(){return this.data===null?null:this.data.toString();}\n"
    "setData(uri:$AndroidUri|null){this.data=uri;return this;}\n"
    "putExtra(key:string,value:any,wide:boolean|null=null){\n"
    "if(typeof value==='number'){\n"
    // A number whose Kotlin type is unknown would be read back as another type.
    "if(wide===null)throw {$exception:'IllegalArgumentException',"
    "message:'Unknown number type of intent extra '+key};\n"
    "if(!Number.isSafeInteger(value)||(!wide&&(value>2147483647||value< "
    "-2147483648)))\n"
    "throw {$exception:'IllegalArgumentException',message:'Inexact intent extra'};\n"
    "delete "
    "this.objects[key];this.extras[key]={type:wide?'long':'int',value:String(value)};\n"
    "}else if(typeof value==='boolean'||typeof value==='string'){\n"
    "delete this.objects[key];this.extras[key]={type:typeof value,value};\n"
    "}else if(value instanceof $AndroidUri){delete "
    "this.objects[key];this.extras[key]={type:'uri',value:value.toString()};\n"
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
    "if(e.type==='uri')return null;if(e.type==='long')return "
    "this.getLongExtra(key,0);\n"
    "if(e.type==='int')return this.getIntExtra(key,0);return e.value;}\n"
    "getStringExtra(key:string):string|null{return "
    "this.hasExtra(key)&&this.extras[key].type==='string'?this.extras[key].value:null;}"
    "\n"
    "getBooleanExtra(key:string,def:boolean):boolean{return "
    "this.hasExtra(key)&&this.extras[key].type==='boolean'?this.extras[key].value:def;}"
    "\n"
    "getIntegerArrayListExtra(key:string):number[]|null{return "
    "this.hasExtra(key)&&this.extras[key].type==='intList'?this.extras[key].value:null;"
    "}\n"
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
