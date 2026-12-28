static Text arguments(Parser *p);

/* Health Connect uses the existing KClass descriptors, calendar and coroutine
 * dispatcher. Never serialize a KClass (it links back to its Java class). */
static Text health_type(Parser *p, Text n, Text owner) {
  static const char *const paths[] = {"HealthConnectClient",
                                      "records.SleepSessionRecord",
                                      "records.HeartRateRecord",
                                      "request.ReadRecordsRequest",
                                      "request.ChangesTokenRequest",
                                      "records.metadata.Metadata",
                                      "time.TimeRangeFilter",
                                      "PermissionController",
                                      NULL};
  if (owner && strncmp(owner, "androidx.health.connect.client.", 31)) {
    return NULL;
  }
  for (int i = 0; paths[i]; i++) {
    Text suffix = paths[i], part = strrchr(suffix, '.');
    Text simple = part ? part + 1 : suffix;
    if (!owner && strcmp(n, simple)) {
      continue;
    }
    Text path = fmt(p, "androidx.health.connect.client.%s", suffix);
    if (owner ? !strcmp(path, owner)
              : has(p->wildcards, fmt(p, "androidx.health.connect.client.%.*s",
                                      (int)(simple - suffix), suffix))) {
      p->health_used = p->zoned_time = p->calendar = p->equality_used = 1;
      return fmt(p, "$HC%s", simple);
    }
  }
  return NULL;
}

/* Named arguments may arrive out of declaration order. Evaluate them once in
 * source order and use the AndroidX parameter names on the wire. */
static Text health_fields(Parser *p, Text names) {
  Text result = "";
  need(p, "(");
  while (!at(p, ")")) {
    Parser q = *p;
    Text key = next(&q), comma = strchr(names, ',');
    if (take(&q, "=")) {
      *p = q;
    } else {
      if (!*names) {
        source_error(p->src, p->start, "too many Health Connect arguments");
      }
      key = comma ? fmt(p, "%.*s", (int)(comma - names), names) : names;
    }
    names = comma ? comma + 1 : "";
    Text value = expr(p, 0);
    result = fmt(p, "%s%s%s:%s", result, *result ? "," : "", key, value);
    if (!take(p, ",")) {
      break;
    }
  }
  need(p, ")");
  return fmt(p, "{%s}", result);
}

static Text health_expression(Parser *p, Text n, Text owner) {
  Text t = health_type(p, n, owner);
  if (!t) {
    return NULL;
  }
  if (at(p, "(")) {
    if (!strcmp(t, "$HCReadRecordsRequest")) {
      return health_fields(p, "recordType,timeRangeFilter,dataOriginFilter,"
                              "ascendingOrder,pageSize,pageToken");
    }
    if (!strcmp(t, "$HCChangesTokenRequest")) {
      return health_fields(p, "recordTypes,dataOriginFilters");
    }
    if (!strcmp(t, "$HCSleepSessionRecord")) {
      return health_fields(p,
                           "startTime,startZoneOffset,endTime,endZoneOffset,metadata");
    }
  }
  if (!strcmp(t, "$HCMetadata") && take(p, ".")) {
    need(p, "unknownRecordingMethod");
    return health_fields(p, "clientRecordId");
  }
  return t;
}

static Text health_member(Parser *p, Text x, Text n) {
  if (!p->health_used || !at(p, "(") || has(p->extensions, n)) {
    return NULL;
  }
  if (!strcmp(n, "containsAll")) {
    return fmt(p, "(($a:any,$b:any)=>$b.every(($v:any)=>$kContains($a,$v)))(%s,%s)", x,
               arguments(p));
  }
  if (!p->in_suspend) {
    return NULL;
  }
  if (!strcmp(n, "deleteRecords")) {
    Text fields = health_fields(p, "recordType,recordIdsList,clientRecordIdsList");
    return fmt(p, "(yield* %s.deleteRecords(%s))", x, fields);
  }
  if (!strcmp(n, "readRecords") || !strcmp(n, "getGrantedPermissions") ||
      !strcmp(n, "insertRecords") || !strcmp(n, "getChangesToken") ||
      !strcmp(n, "getChanges")) {
    return fmt(p, "(yield* %s.%s(%s))", x, n, arguments(p));
  }
  return NULL;
}

static const char health_support[] =
    "import {service as $hcService} from 'ziran';\n"
    "const $hcHost=$hcService('health-connect');\n"
    "type $HCSleepSessionRecord=any;\n"
    "type $HCHeartRateRecord=any;\n"
    "type $HCReadRecordsRequest=any;\n"
    "type $HCChangesTokenRequest=any;\n"
    "type $HCMetadata=any;\n"
    "function $hcCall(request:any):any {\n"
    " const raw=$hcHost(JSON.stringify(request));\n"
    " const reply=raw?JSON.parse(raw):null;\n"
    " if(!reply||reply.error){const "
    "name=reply?reply.error:'IllegalStateException';throw "
    "{$exception:name,message:name};}\n"
    " return reply;\n"
    "}\n"
    "function* $hcWait(request:any):Generator<any,any,any>{\n"
    " return yield (c:any)=>{\n"
    "  const job=c.context&&c.context.job;\n"
    "  if(job&&job.isCancelled){c.resumeWithException(job.cause);return;}\n"
    "  request.op='launch';\n"
    "  const id=$hcCall(request).id;\n"
    "  let stop:any;\n"
    "  const poll=()=>{\n"
    "   let reply:any;\n"
    "   try{reply=$hcCall({op:'poll',id});}\n"
    "   catch(e){if(job)job.cancelWait=null;c.resumeWithException(e);return;}\n"
    "   if(reply.pending){stop=$kSchedule(poll,20);return;}\n"
    "   if(job)job.cancelWait=null;\n"
    "   c.resume(reply.value);\n"
    "  };\n"
    "  stop=$kSchedule(poll,0);\n"
    "  "
    "if(job)job.cancelWait=()=>{stop();job.cancelWait=null;try{$hcCall({op:'cancel',id}"
    ");}finally{c.resumeWithException(job.cause);}};\n"
    " };\n"
    "}\n"
    "function $hcInterval(r:any){r.startTime=new $KInstant(r.startTime);r.endTime=new "
    "$KInstant(r.endTime);}\n"
    "function $hcRecord(r:any){\n"
    " $hcInterval(r);\n"
    " if(r.samples)for(const s of r.samples)s.time=new $KInstant(s.time);\n"
    " if(r.stages)for(const s of r.stages)$hcInterval(s);\n"
    "}\n"
    "class $HCTimeRangeFilter {\n"
    " static between(start:any,end:any):any{return "
    "{start:start.toEpochMilli(),end:end.toEpochMilli()};}\n"
    "}\n"
    "class $HCPermissionController {\n"
    " *getGrantedPermissions():Generator<any,any,any>{return $kSet(yield* "
    "$hcWait({method:'getGrantedPermissions'}));}\n"
    "}\n"
    "class $HCHealthConnectClient {\n"
    " permissionController=new $HCPermissionController();\n"
    " static getSdkStatus(context:any):number{return $hcCall({op:'status'}).value;}\n"
    " static get ACTION_HEALTH_CONNECT_SETTINGS():string{return "
    "$hcCall({op:'settings'}).value;}\n"
    " static "
    "getOrCreate(context:any):$HCHealthConnectClient{$hcCall({op:'open'});return new "
    "$HCHealthConnectClient();}\n"
    " *readRecords(q:any):Generator<any,any,any>{\n"
    "  const page=yield* "
    "$hcWait({method:'readRecords',recordType:q.recordType.simpleName,timeRangeFilter:"
    "q.timeRangeFilter,pageToken:q.pageToken,pageSize:q.pageSize,ascendingOrder:q."
    "ascendingOrder});\n"
    "  for(const r of page.records)$hcRecord(r);\n"
    "  return page;\n"
    " }\n"
    " *insertRecords(batch:any[]):Generator<any,any,any>{\n"
    "  const "
    "records=batch.map((r:any)=>({startTime:r.startTime.toEpochMilli(),endTime:r."
    "endTime.toEpochMilli(),startZoneOffset:r.startZoneOffset===null?null:r."
    "startZoneOffset.getTotalSeconds(),endZoneOffset:r.endZoneOffset===null?null:r."
    "endZoneOffset.getTotalSeconds(),metadata:r.metadata}));\n"
    "  return yield* $hcWait({method:'insertRecords',records});\n"
    " }\n"
    " *deleteRecords(q:any):Generator<any,any,any>{\n"
    "  const "
    "range=q.timeRangeFilter||(q.recordIdsList&&!Array.isArray(q.recordIdsList)?q."
    "recordIdsList:undefined);\n"
    "  return yield* "
    "$hcWait({method:'deleteRecords',recordType:q.recordType.simpleName,"
    "timeRangeFilter:range,recordIdsList:q.recordIdsList,clientRecordIdsList:q."
    "clientRecordIdsList});\n"
    " }\n"
    " *getChangesToken(q:any):Generator<any,any,any>{return yield* "
    "$hcWait({method:'getChangesToken',recordTypes:q.recordTypes.map((t:any)=>t."
    "simpleName)});}\n"
    " *getChanges(token:string):Generator<any,any,any>{const page=yield* "
    "$hcWait({method:'getChanges',token});for(const change of "
    "page.changes)if(change.record)$hcRecord(change.record);return page;}\n"
    "}\n";
