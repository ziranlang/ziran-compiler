/* Health Connect observations retain the supplied Instant and unit objects.
 * Only the nested value is available here, not the enclosing record builder. */
typedef struct {
  const char *record, *name, *signature, *getter, *unit, *label;
  int lower, upper;
} HealthSample;

static const HealthSample health_samples[] = {
    {"HeartRateRecord", "HeartRateSample", "JT", "getBeatsPerMinute", NULL,
     "beatsPerMinute", 1, 300},
    {"StepsCadenceRecord", "StepsCadenceRecordSample", "DT", "getRate", NULL, "rate", 0,
     10000},
    {"PowerRecord", "PowerRecordSample", "PT", "getPower", "Power", "power", 0, 100000},
    {"SpeedRecord", "SpeedRecordSample", "VT", "getSpeed", "Velocity", "speed", 0,
     1000000},
    {"SkinTemperatureRecord", "Delta", "CT", "getDelta", "TemperatureDelta",
     "temperature delta", -30, 30},
    {"SleepSessionRecord", "Stage", "TTI", "getType", NULL, "stageType", 0, 7},
};

static const HealthSample *health_sample(const char *owner) {
  if (!owner || java_profile() == JAVA_JDK ||
      strncmp(owner, goal_package, sizeof goal_package - 1) ||
      owner[sizeof goal_package - 1] != '.') {
    return NULL;
  }
  const char *record = owner + sizeof goal_package;
  const char *dot = strchr(record, '.');
  if (dot) {
    for (size_t i = 0; i < sizeof health_samples / sizeof *health_samples; i++) {
      const HealthSample *s = health_samples + i;
      if (strlen(s->record) == (size_t)(dot - record) &&
          !strncmp(record, s->record, dot - record) && !strcmp(dot + 1, s->name)) {
        return s;
      }
    }
  }
  return NULL;
}

static void health_sample_imports(Java *j, Name **types, const char *owner) {
  if (java_profile() == JAVA_JDK ||
      strncmp(owner, goal_package, sizeof goal_package - 1)) {
    return;
  }
  for (size_t i = 0; i < sizeof health_samples / sizeof *health_samples; i++) {
    const HealthSample *s = health_samples + i;
    if (!strcmp(owner, goal_package) && !lookup(*types, s->record)) {
      const char *record = format(j, "%s.%s", owner, s->record);
      declare(j, types, s->record, record, 0);
      declare(j, &(*types)->nested, s->name, format(j, "%s.%s", record, s->name), 0);
    } else if (owner[sizeof goal_package - 1] == '.' &&
               !strcmp(owner + sizeof goal_package, s->record) &&
               !lookup(*types, s->name)) {
      declare(j, types, s->name, format(j, "%s.%s", owner, s->name), 0);
    }
  }
}

static const char *health_sample_type(Java *j, const HealthSample *s) {
  j->health_samples |= 1u << (s - health_samples);
  j->throwables = 1;
  j->calendar |= JAVA_EPOCH_INSTANT;
  if (s->unit) {
    health_unit_type(j, health_unit(j, goal_parameter(j, s->unit)));
  } else if (s->signature[0] == 'D') {
    j->wrappers = j->builders = j->math_calls = 1;
    j->numeric |= 3;
  }
  return format(j, "$Health%s", s->name);
}

static const char *health_sample_getter(Java *j, const HealthSample *s,
                                        const char *name) {
  if (strncmp(name, "get", 3) || !strcmp(name, "getClass")) {
    return NULL;
  }
  expect(j, "(");
  expect(j, ")");
  char code = s->signature[0];
  if (!strcmp(name, s->getter)) {
    write_word(j, ".reading");
    return s->unit       ? goal_parameter(j, s->unit)
           : code == 'J' ? "long"
           : code == 'D' ? "double"
                         : "int";
  }
  if (code == 'T' && (!strcmp(name, "getStartTime") || !strcmp(name, "getEndTime"))) {
    write_word(j, !strcmp(name, "getStartTime") ? ".start" : ".end");
  } else if (code != 'T' && !strcmp(name, "getTime")) {
    write_word(j, ".time");
  } else {
    error(j, "unknown Health Connect sample getter");
  }
  return "java.time.Instant";
}

static int emit_health_samples(Java *j) {
  int interval = 0;
  for (size_t i = 0; i < sizeof health_samples / sizeof *health_samples; i++) {
    if (!(j->health_samples & (1u << i))) {
      continue;
    }
    const HealthSample *s = health_samples + i;
    if (s->signature[0] == 'T') {
      interval = 1;
      /* StageType.VALID_TYPES is the contiguous set 0..7 in API 37. */
      wrap(j, 0,
           "class $HealthStage{start:$Calendar;end:$Calendar;reading:number;"
           "constructor(a:any,b:any,t:number){if(t<0||t>7)$exerciseInvalid('Unknown "
           "Intdef value: '+t+' for Intdef: StageType.');"
           "$exerciseInterval(a,b);this.start=a;this.end=b;this.reading=t;}"
           "equals(o:any):boolean{return this===o||o instanceof "
           "$HealthStage&&this.reading===o.reading&&$sameInterval(this,o);}"
           "hashCode():number{return (31*$intervalHash(this)+this.reading)|0;}}",
           "");
      continue;
    }
    /* Android compares timestamps in milliseconds but hashes the exact Instant.
     * Cadence uses primitive equality even for NaN. Valid heart rates fit in an int. */
    int bpm = s->signature[0] == 'J';
    const char *type = s->unit ? format(j, "$Health%s", s->unit) : "number";
    const char *hash = s->unit ? "this.reading.hashCode()"
                       : bpm   ? "this.reading"
                               : "$boxHash('Double',this.reading)";
    /* Both missing references raise the same message-less exception. Keep
     * successful construction free of calls to the throwing helper. */
    const char *missing = s->unit ? "x==null||t==null" : "t==null";
    const char *decimal = bpm ? "String" : "$builderDecimal";
    wrap(j, 0,
         format(j,
                "class "
                "$Health%s{reading:%s;time:$Calendar;constructor(x:any,t:any){if(%s)$"
                "healthNull();const n=%s;"
                "if(n<%d||n>%d)$exerciseInvalid('%s'+(n<%d?' must not be less than ':' "
                "must not be more than ')+%s(n<%d?%d:%d)+', currently '+%s(n));"
                "this.reading=x;this.time=t;}"
                "equals(o:any):boolean{return o instanceof "
                "$Health%s&&%s&&this.time.toEpochMilli()===o.time.toEpochMilli();}"
                "hashCode():number{return ((31+%s)*31+this.time.hashCode())|0;}}",
                s->name, type, missing, s->unit ? "x.v" : "x", s->lower, s->upper,
                s->label, s->lower, decimal, s->lower, s->lower, s->upper, decimal,
                s->name,
                s->unit ? "this.reading.equals(o.reading)" : "this.reading===o.reading",
                hash),
         "");
  }
  return interval;
}
