#include "../java/parser.h"

/* AndroidX connect-client 1.1.0 exposes these as compile-time Int constants.
 * The settings action and SDK status query are runtime properties. */
static Text health_constant(Text path) {
  static const struct {
    const char *field, *value;
  } fields[] = {
      {"records.SleepSessionRecord.STAGE_TYPE_UNKNOWN", "0"},
      {"records.SleepSessionRecord.STAGE_TYPE_AWAKE", "1"},
      {"records.SleepSessionRecord.STAGE_TYPE_SLEEPING", "2"},
      {"records.SleepSessionRecord.STAGE_TYPE_OUT_OF_BED", "3"},
      {"records.SleepSessionRecord.STAGE_TYPE_LIGHT", "4"},
      {"records.SleepSessionRecord.STAGE_TYPE_DEEP", "5"},
      {"records.SleepSessionRecord.STAGE_TYPE_REM", "6"},
      {"records.SleepSessionRecord.STAGE_TYPE_AWAKE_IN_BED", "7"},
      {"HealthConnectClient.SDK_UNAVAILABLE", "1"},
      {"HealthConnectClient.SDK_UNAVAILABLE_PROVIDER_UPDATE_REQUIRED", "2"},
      {"HealthConnectClient.SDK_AVAILABLE", "3"},
  };

  static const char prefix[] = "androidx.health.connect.client.";
  if (strncmp(path, prefix, sizeof(prefix) - 1)) {
    return NULL;
  }
  path += sizeof(prefix) - 1;
  for (size_t i = 0; i < sizeof(fields) / sizeof(fields[0]); i++) {
    if (!strcmp(path, fields[i].field)) {
      return fields[i].value;
    }
  }
  return NULL;
}

static int android_namespace(Text path) {
  return !strncmp(path, "android.", 8) ||
         !strncmp(path, "androidx.health.connect.client.",
                  sizeof("androidx.health.connect.client.") - 1);
}

static Text android_field(Parser *p, Text path) {
  if (strncmp(path, "android.", 8)) {
    return health_constant(path);
  }
  Text field = strrchr(path, '.');
  if (!field ||
      (!isupper((unsigned char)field[1]) && strncmp(path, "android.R.", 10))) {
    return NULL;
  }
  return java_sdk_constant(p->src->arena, p->compiler_root,
                           fmt(p, "%.*s#%s", (int)(field - path), path, field + 1));
}

/* Resolve aliases, wildcard imports and fully qualified Android fields.
 * Do not consume a suffix such as .toString() after the field. */
static Text android_constant(Parser *p, Text n, Text owner) {
  int qualified = !strcmp(n, "android") || !strcmp(n, "androidx");
  if (!owner && !qualified && !isupper((unsigned char)*n)) {
    return NULL;
  }
  if (owner && !android_namespace(owner)) {
    return NULL;
  }
  Parser look = *p;
  Text path = owner ? owner : n;
  for (int depth = 0; depth < 12; depth++) {
    if (!strcmp(path, "android.provider.Settings.System.DEFAULT_ALARM_ALERT_URI")) {
      *p = look;
      p->android_context = p->map_used = p->alarm_used = p->broadcast_used =
          p->intent_used = p->android_uri = 1;
      return "$AndroidUri.parse($kAlarmRequest({op:'defaultAlarm'}).uri)";
    }
    Text result = android_field(p, path);
    if (!owner && !qualified) {
      for (Name *star = p->wildcards; star; star = star->next) {
        if (!android_namespace(star->name)) {
          continue;
        }
        Text candidate = android_field(p, fmt(p, "%s%s", star->name, path));
        if (candidate) {
          if (result) {
            return NULL;
          }
          result = candidate;
        }
      }
    }
    if (result) {
      *p = look;
      return fmt(p, "(%s)", result);
    }
    if (!take(&look, ".") || !letter(*look.token)) {
      break;
    }
    path = fmt(p, "%s.%s", path, next(&look));
  }
  return NULL;
}

/* Bluetooth callbacks run on the ZX thread. Android owns all radio I/O. */
static Text android_bluetooth_type(Parser *p, Text n, Text path, int imported) {
  static Text const names[] = {"BluetoothManager",
                               "BluetoothAdapter",
                               "BluetoothProfile",
                               "BluetoothStatusCodes",
                               "BluetoothDevice",
                               "BluetoothGatt",
                               "BluetoothGattCallback",
                               "BluetoothGattDescriptor",
                               "BluetoothGattService",
                               "BluetoothGattCharacteristic",
                               NULL};
  Text simple = !strncmp(path, "android.bluetooth.", 18)               ? path + 18
                : !imported && has(p->wildcards, "android.bluetooth.") ? n
                                                                       : NULL;
  if (simple) {
    for (int i = 0; names[i]; i++) {
      if (!strcmp(simple, names[i])) {
        p->android_context = p->gatt_used = p->map_used = 1;
        return fmt(p, "$K%s", simple);
      }
    }
  }
  return NULL;
}

static const char android_gatt_members[] =

    "checkSelfPermission(permission:string){return "
    "$kGatt({op:'checkSelfPermission',permission}).result;}";
static const char android_gatt_support[] =
    "const $kGattService=$kService('gatt');\n"
    "function $kGatt(request:any):any{\n"
    "const wire=$kGattService(JSON.stringify(request));\n"
    "const reply=wire?JSON.parse(wire):null;\n"
    "if(!reply||reply.ok!==true)throw "
    "{$exception:reply?reply.error:'IllegalStateException',message:'Android Bluetooth "
    "'+request.op};\n"
    "return reply;\n"
    "}\n"
    "class $KBuild{static get VERSION(){return "
    "{SDK_INT:$kGatt({op:'ready'}).sdkInt};}}\n"
    "class $KSystemClock{static elapsedRealtime(){return "
    "$kGatt({op:'elapsedRealtime'}).result;}}\n"
    "class $KBluetoothManager{get adapter(){return "
    "$kGatt({op:'ready'}).available?$kAdapter:null;}}\n"
    "class $KBluetoothAdapter{\n";
static const char android_gatt_methods[] =
    "get isEnabled(){return $kGatt({op:'ready'}).enabled;}\n"
    "static checkBluetoothAddress(address:string){return "
    "$kGatt({op:'checkBluetoothAddress',address}).result;}\n"
    "getRemoteDevice(address:string){if(!$KBluetoothAdapter.checkBluetoothAddress("
    "address))throw {$exception:'IllegalArgumentException',message:'Invalid Bluetooth "
    "address'};return new $KBluetoothDevice(address);}\n"
    "}\n"
    "const $kAdapter=new $KBluetoothAdapter();\n"
    "const $kBluetooth=new $KBluetoothManager();\n"
    "class $KBluetoothProfile{static readonly STATE_DISCONNECTED=0;static readonly "
    "STATE_CONNECTED=2;}\n"
    "class $KBluetoothStatusCodes{static readonly SUCCESS=0;}\n"
    "class $KBluetoothGattCallback{}\n"
    "class $KBluetoothDevice{\n"
    "static readonly TRANSPORT_LE=2;\n"
    "static readonly BOND_NONE=10;static readonly BOND_BONDING=11;static readonly "
    "BOND_BONDED=12;\n"
    "address:string;\n"
    "constructor(address:string){this.address=address;}\n"
    "get bondState():number{return "
    "$kGatt({op:'bondState',address:this.address}).result;}\n"
    "createBond():boolean{return "
    "$kGatt({op:'createBond',address:this.address}).result;}\n"
    "connectGatt(context:any,autoConnect:boolean,callback:any,transport:number){\n"
    "const reply=$kGatt({op:'connect',address:this.address,autoConnect,transport});\n"
    "const client=new $KBluetoothGatt(reply.handle,callback,this);\n"
    "$kClients[reply.handle]=client;\n"
    "if(!$kPolling){$kPolling=true;$kSchedule($kPoll,20);}\n"
    "return client;\n"
    "}\n"
    "}\n"
    "const $kClients:any={};\n"
    "let $kPolling=false;\n"
    "function $kPoll(){\n"
    "try{\n"
    "for(let n=0;n<256;n++){\n"
    "const event=$kGatt({op:'poll'});\n"
    "if(event.event==='none')break;\n"
    "const client=$kClients[event.handle];\n"
    "if(client)client.dispatch(event);\n"
    "}\n"
    "}finally{\n"
    "$kPolling=Object.keys($kClients).length!==0;\n"
    "if($kPolling)$kSchedule($kPoll,20);\n"
    "}\n"
    "}\n"
    "function $kBytes(hex:string){const bytes:number[]=[];for(let "
    "i=0;i<hex.length;i+=2){const "
    "n=parseInt(hex.slice(i,i+2),16);bytes.push(n<128?n:n-256);}return bytes;}\n"
    "function $kHex(bytes:number[]){const digits='0123456789abcdef';let "
    "hex='';for(const n of bytes)hex+=digits[(n>>4)&15]+digits[n&15];return hex;}\n"
    "class $KBluetoothGattDescriptor{\n"
    "static get ENABLE_NOTIFICATION_VALUE(){return [1,0];}\n"
    "handle:number;value:number[]|null=null;uuid:any;\n"
    "constructor(handle:number,uuid:any){this.handle=handle;this.uuid=uuid;}\n"
    "}\n"
    "class $KBluetoothGattCharacteristic{\n"
    "static readonly PROPERTY_READ=2;\n"
    "client:any;handle:number;properties:number;value:number[]|null=null;uuid:any;\n"
    "constructor(client:any,handle:number,uuid:any,properties:number){this.client="
    "client;this.handle=handle;this.uuid=uuid;this.properties=properties;}\n"
    "getDescriptor(uuid:any){return this.client.lookup('getDescriptor',uuid,this);}\n"
    "}\n"
    "class $KBluetoothGattService{\n"
    "client:any;handle:number;uuid:any;\n"
    "constructor(client:any,handle:number,uuid:any){this.client=client;this.handle="
    "handle;this.uuid=uuid;}\n"
    "getCharacteristic(uuid:any){return "
    "this.client.lookup('getCharacteristic',uuid,this);}\n"
    "}\n"
    "class $KBluetoothGatt{\n"
    "static readonly GATT_SUCCESS=0;\n"
    "handle:number;callback:any;device:any;children:any={};\n"
    "constructor(handle:number,callback:any,device:any){this.handle=handle;this."
    "callback=callback;this.device=device;}\n"
    "disconnect(){$kGatt({op:'disconnect',handle:this.handle});}\n"
    "close(){if(!$kClients[this.handle])return;$kGatt({op:'close',handle:this.handle});"
    "delete $kClients[this.handle];this.children={};}\n"
    "discoverServices(){return "
    "$kGatt({op:'discoverServices',handle:this.handle}).result;}\n"
    "getService(uuid:any){return this.lookup('getService',uuid,null);}\n"
    "child(item:any){if(!item||this.children[item.handle]!==item)throw "
    "{$exception:'IllegalArgumentException',message:'Invalid Bluetooth "
    "attribute'};return item.handle;}\n"
    "lookup(op:string,uuid:any,parent:any):any{\n"
    "const request:any={op,handle:this.handle,uuid:uuid.toString()};\n"
    "if(op==='getCharacteristic')request.service=this.child(parent);\n"
    "if(op==='getDescriptor')request.characteristic=this.child(parent);\n"
    "const result=$kGatt(request);const id=result.handle;\n"
    "if(!id)return null;\n"
    "if(!this.children[id])this.children[id]=op==='getService'?new "
    "$KBluetoothGattService(this,id,uuid):op==='getCharacteristic'?new "
    "$KBluetoothGattCharacteristic(this,id,uuid,result.properties):new "
    "$KBluetoothGattDescriptor(id,uuid);\n"
    "return this.children[id];\n"
    "}\n"
    "setCharacteristicNotification(item:any,enable:boolean){return "
    "$kGatt({op:'setCharacteristicNotification',handle:this.handle,characteristic:this."
    "child(item),enable}).result;}\n"
    "readCharacteristic(item:any){return "
    "$kGatt({op:'readCharacteristic',handle:this.handle,characteristic:this.child(item)"
    "}).result;}\n"
    "writeDescriptor(item:any,bytes?:number[]):any{\n"
    "const data=bytes===undefined?item.value:bytes;\n"
    "if(data===null)return false;\n"
    "const "
    "reply=$kGatt({op:'writeDescriptor',handle:this.handle,descriptor:this.child(item),"
    "value:$kHex(data)});\n"
    "return bytes===undefined?reply.result:reply.status;\n"
    "}\n"
    "dispatch(e:any){\n"
    "const cb=this.callback;\n"
    "if(e.event==='connectionStateChange'){\n"
    "if(e.newState===0)this.children={};\n"
    "if(cb.onConnectionStateChange)cb.onConnectionStateChange(this,e.status,e.newState)"
    ";\n"
    "}else if(e.event==='servicesDiscovered'){\n"
    "this.children={};if(cb.onServicesDiscovered)cb.onServicesDiscovered(this,e.status)"
    ";\n"
    "}else if(e.event==='descriptorWrite'){\n"
    "const "
    "d=this.children[e.descriptor];if(d&&cb.onDescriptorWrite)cb.onDescriptorWrite("
    "this,d,e.status);\n"
    "}else{\n"
    "const c=this.children[e.characteristic];if(!c)return;\n"
    "const value=$kBytes(e.value);c.value=value.slice();\n"
    "const modern=$KBuild.VERSION.SDK_INT>=33;\n"
    "if(e.event==='characteristicRead'&&cb.onCharacteristicRead){\n"
    "if(modern&&(cb.onCharacteristicRead$arity4||cb.onCharacteristicRead.length===4))"
    "cb.onCharacteristicRead(this,c,value,e.status);else "
    "cb.onCharacteristicRead(this,c,e.status);\n"
    "}else if(e.event==='characteristicChanged'&&cb.onCharacteristicChanged){\n"
    "if(modern&&(cb.onCharacteristicChanged$arity3||cb.onCharacteristicChanged.length=="
    "=3))cb.onCharacteristicChanged(this,c,value);else "
    "cb.onCharacteristicChanged(this,c);\n"
    "}\n"
    "}\n"
    "}\n"
    "}\n";
