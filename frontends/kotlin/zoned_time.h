/* Keep the system zone unresolved until the instant is known. The Java
 * calendar's $systemOffset samples the current instant, which can be on
 * the opposite side of a daylight saving transition. */
static const char kotlin_zoned_time_support[] =
    "class $KSystemZone {"
    "offset(seconds:number):$Calendar{const parts:any=localTime(seconds);"
    "return $zone(-parts.offset*60);}"
    /* Bracket the wall clock with offsets on either side of a possible
     * transition. Try the pre-transition offset first (earlier instant in
     * an overlap). If neither instant maps back, applying the old offset
     * advances through the gap by its actual size, including skipped days. */
    "resolve(local:$Calendar):$Zoned{const wall=local.toEpochSecond($zone(0));"
    "const before=this.offset(wall-86400);"
    "let instant=local.toInstant(before);"
    "let actual=this.offset(instant.getEpochSecond());"
    "if(actual.z!==before.z){const after=this.offset(wall+86400);"
    "const candidate=local.toInstant(after);"
    "if(this.offset(candidate.getEpochSecond()).z===after.z){"
    "instant=candidate;actual=after;}}"
    "return instant.atZone(actual);}}\n"
    "function $kAtZone(value:any,zone:any):any{"
    "if(value instanceof $Calendar&&zone instanceof $KSystemZone)"
    "return zone.resolve(value);return value.atZone(zone);}\n"
    "function $kWeekday(value:any):number{"
    "if(value instanceof $Calendar||value instanceof $Zoned)"
    "return value.getDayOfWeek().getValue();return value.dayOfWeek.value;}\n"
    "class $KInstant {value:$Calendar;"
    "constructor(ms:number){this.value=$calendar('Instant','ofEpochMilli',ms);}"
    "toEpochMilli():number{return this.value.toEpochMilli();}"
    "atZone(zone:$KSystemZone):$Zoned{"
    "return this.value.atZone(zone.offset(this.value.getEpochSecond()));}}\n"
    "class $KTimeFormatter {pattern:string;"
    "constructor(pattern:string){if(pattern!=='HH:mm'&&pattern!=='HH:mm:ss')"
    "throw new Error('Unsupported DateTimeFormatter pattern: '+pattern);"
    "this.pattern=pattern;}"
    "format(time:$Calendar):string{const hm=$pad(time.getHour(),2)+':'"
    "+$pad(time.getMinute(),2);return this.pattern==='HH:mm'?hm:hm+':'"
    "+$pad(time.getSecond(),2);}}\n";

static Text kotlin_time_type(Parser *p, Text n, Text owner) {
  if (!owner && lookup(p->source_types, n)) {
    return NULL;
  }
  Text type = NULL;
  if (owner
          ? !strcmp(owner, "java.time.format.DateTimeFormatter")
          : !strcmp(n, "DateTimeFormatter") && has(p->wildcards, "java.time.format.")) {
    type = "$KTimeFormatter";
  } else if (owner ? !strcmp(owner, "java.time.ZoneId")
                   : p->time_star && !strcmp(n, "ZoneId")) {
    type = "$KSystemZone";
  } else if (owner ? !strcmp(owner, "java.time.Instant")
                   : p->time_star && !strcmp(n, "Instant")) {
    type = "$KInstant";
  } else if (owner ? !strcmp(owner, "java.time.LocalTime")
                   : p->time_star && !strcmp(n, "LocalTime")) {
    type = "$Calendar";
  } else if (owner ? !strcmp(owner, "java.time.ZonedDateTime")
                   : p->time_star && !strcmp(n, "ZonedDateTime")) {
    type = "$Zoned";
  }
  if (type) {
    p->calendar = p->zoned_time = 1;
  }
  return type;
}

static Text arguments(Parser *p);

static Text kotlin_time_primary(Parser *p, Text n, Text owner, Numeric *kind) {
  Parser look = *p;
  if (!take(&look, ".")) {
    return NULL;
  }
  if ((owner ? !strcmp(owner, "java.lang.System") : !strcmp(n, "System")) &&
      take(&look, "currentTimeMillis")) {
    need(&look, "(");
    need(&look, ")");
    *p = look;
    *kind = WIDE_INTEGER;
    return "Date.now()";
  }
  Text type = kotlin_time_type(&look, n, owner);
  if (!type) {
    return NULL;
  }
  if (!strcmp(type, "$KSystemZone") && take(&look, "systemDefault")) {
    need(&look, "(");
    need(&look, ")");
    *p = look;
    return "new $KSystemZone()";
  }
  if ((!strcmp(type, "$KInstant") && take(&look, "ofEpochMilli")) ||
      (!strcmp(type, "$KTimeFormatter") && take(&look, "ofPattern"))) {
    *p = look;
    return fmt(p, "new %s(%s)", type, arguments(p));
  }
  if (!strcmp(type, "$Calendar") && take(&look, "of")) {
    *p = look;
    return fmt(p, "$calendar('LocalTime','of',%s)", arguments(p));
  }
  return NULL;
}

static Text kotlin_time_member(Parser *p, Text x, Text dot, Text n, Numeric *kind) {
  if ((!p->calendar && !p->time_star) || strcmp(dot, ".")) {
    return NULL;
  }
  if (!strcmp(n, "dayOfWeek")) {
    Parser look = *p;
    if (take(&look, ".") && take(&look, "value") && !at(&look, "(")) {
      *p = look;
      p->calendar = p->zoned_time = 1;
      *kind = INTEGER;
      return fmt(p, "$kWeekday(%s)", x);
    }
  }
  if (!strcmp(n, "atZone") && at(p, "(")) {
    p->calendar = p->zoned_time = 1;
    return fmt(p, "$kAtZone(%s,%s)", x, arguments(p));
  }
  if (!strcmp(n, "toEpochMilli") && at(p, "(")) {
    *kind = WIDE_INTEGER;
  }
  return NULL;
}
