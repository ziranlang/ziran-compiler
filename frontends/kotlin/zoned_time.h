/* Resolve each instant using the requested region. Check both sides of
 * a transition so gaps yield no offsets and overlaps yield earlier first. */
static const char kotlin_zoned_time_support[] =
    "class $KSystemZone {\n"
    "  id:string; fixed:$Calendar|null=null; formatter:any=null;\n"
    "  constructor(id:string|null=null){\n"
    "    this.id=id===null?'':id;\n"
    "    if(id===null)return;\n"
    "    if(id==='')throw new Error('Empty zone ID');\n"
    "    "
    "if(id==='Z'||id.startsWith('+')||id.startsWith('-'))this.fixed=$readOffset(id);\n"
    "    else if(id==='UTC'||id==='UT'||id==='GMT')this.fixed=$zone(0);\n"
    "    else "
    "if(/^(GMT|UTC|UT)[+-]/.test(id))this.fixed=$readOffset(id.replace(/^(GMT|UTC|UT)/"
    ",''));\n"
    "    else this.formatter=new "
    "Intl.DateTimeFormat('en-US',{timeZone:id,timeZoneName:'longOffset'});\n"
    "  }\n"
    "  get rules():$KSystemZone{return this;}\n"
    "  offset(seconds:number):$Calendar{\n"
    "    if(this.fixed!==null)return this.fixed;\n"
    "    if(this.formatter===null){const parts:any=localTime(seconds);return "
    "$zone(-parts.offset*60);}\n"
    "    for(const part of this.formatter.formatToParts(seconds*1000)){\n"
    "      if(part.type==='timeZoneName')return "
    "part.value==='GMT'?$zone(0):$readOffset(part.value.slice(3));\n"
    "    }\n"
    "    throw new Error('Missing time zone offset');\n"
    "  }\n"
    "  getOffset(instant:any):$Calendar{return "
    "this.offset(instant.getEpochSecond());}\n"
    "  getValidOffsets(local:$Calendar):$Calendar[]{\n"
    "    const wall=local.toEpochSecond($zone(0));\n"
    "    const earlier=this.offset(wall-86400);const later=this.offset(wall+86400);\n"
    "    const result:$Calendar[]=[];\n"
    "    if(this.offset(wall-earlier.z).z===earlier.z)result.push(earlier);\n"
    "    "
    "if(earlier.z!==later.z&&this.offset(wall-later.z).z===later.z)result.push(later);"
    "\n"
    "    return result;\n"
    "  }\n"
    "  resolve(local:$Calendar):$Zoned{\n"
    "    const wall=local.toEpochSecond($zone(0));const "
    "offsets=this.getValidOffsets(local);\n"
    "    const first=offsets.length===0?this.offset(wall-86400):offsets[0];\n"
    "    const instant=local.toInstant(first);return "
    "instant.atZone(this.getOffset(instant));\n"
    "  }\n"
    "}\n"
    "function $kAtZone(value:any,zone:any):any{\n"
    "  if(value instanceof $Calendar&&zone instanceof $KSystemZone)return "
    "value.k==='Instant'?value.atZone(zone.getOffset(value)):zone.resolve(value);\n"
    "  return value.atZone(zone);\n"
    "}\n"
    "function $kOffset(value:any):any{return value instanceof "
    "$Zoned?value.getOffset():value.offset;}\n"
    "function $kWeekday(value:any):number{\n"
    "  if(value instanceof $Calendar||value instanceof $Zoned)return "
    "value.getDayOfWeek().getValue();\n"
    "  return value.dayOfWeek.value;\n"
    "}\n"
    "class $KInstant {\n"
    "  value:$Calendar;\n"
    "  constructor(ms:number){this.value=$calendar('Instant','ofEpochMilli',ms);}\n"
    "  getEpochSecond():number{return this.value.getEpochSecond();}\n"
    "  toEpochMilli():number{return this.value.toEpochMilli();}\n"
    "  minusSeconds(n:number):$KInstant{return new "
    "$KInstant(this.toEpochMilli()-1000*n);}\n"
    "  plusSeconds(n:number):$KInstant{return new "
    "$KInstant(this.toEpochMilli()+1000*n);}\n"
    "  atZone(zone:$KSystemZone|$Calendar):$Zoned{return this.value.atZone(zone "
    "instanceof $Calendar?zone:zone.getOffset(this));}\n"
    "}\n"
    "function $kDefaultLocale():string{return new "
    "Intl.DateTimeFormat().resolvedOptions().locale;}\n"
    "class $KTimeFormatter {\n"
    "  "
    "pattern:string;locale:string|undefined;zone:$KSystemZone|$Calendar|null=null;"
    "strict=false;\n"
    "  "
    "constructor(pattern:string,locale?:string){this.pattern=pattern;this.locale="
    "locale;}\n"
    "  withZone(zone:$KSystemZone|$Calendar):$KTimeFormatter{const f=new "
    "$KTimeFormatter(this.pattern,this.locale);f.zone=zone;f.strict=this.strict;return "
    "f;}\n"
    "  withResolverStyle(style:string):$KTimeFormatter{const f=new "
    "$KTimeFormatter(this.pattern,this.locale);f.zone=this.zone;f.strict=style==='"
    "STRICT';return f;}\n"
    "  parse(text:string):$Calendar{\n"
    "    if(this.pattern!=='dd. MM. uuuu H:mm'||!this.strict)throw new "
    "Error('Unsupported date parser: '+this.pattern);\n"
    "    const m=/^([0-9]{2})\\. ([0-9]{2})\\. ([0-9]{4}) "
    "([0-9]{1,2}):([0-9]{2})$/.exec(text);\n"
    "    if(!m||m[0]!==text||Number(m[4])>23||Number(m[5])>59)throw new "
    "Error('DateTimeParseException');\n"
    "    return new "
    "$Calendar('LocalDateTime',Number(m[3]),Number(m[2]),Number(m[1]),Number(m[4])*"
    "3600+Number(m[5])*60,0,0);\n"
    "  }\n"
    "  format(value:any):string{\n"
    "    let time:any=value;\n"
    "    if(this.zone!==null)time=$kAtZone(value,this.zone);\n"
    "    let result='';const pattern=this.pattern;\n"
    "    for(let i=0;i<pattern.length;){\n"
    "      const c=pattern[i];let j=i+1;while(j<pattern.length&&pattern[j]===c)j++;\n"
    "      const width=j-i;const token=pattern.slice(i,j);i=j;\n"
    "      if(c==='H')result+=$pad(time.getHour(),width);\n"
    "      else if(c==='m')result+=$pad(time.getMinute(),width);\n"
    "      else if(c==='s')result+=$pad(time.getSecond(),width);\n"
    "      else if(c==='S'&&width<=9)result+=$pad(time.getNano(),9).slice(0,width);\n"
    "      else if(c==='d')result+=$pad(time.getDayOfMonth(),width);\n"
    "      else if(c==='u'||c==='y')result+=$pad(time.getYear(),width);\n"
    "      else if(c==='M'&&width<=2)result+=$pad(time.getMonthValue(),width);\n"
    "      else if(c==='M'||c==='E'){\n"
    "        const label=width===5?'narrow':width===4?'long':'short';\n"
    "        const options:any={timeZone:'UTC'};if(c==='M')options.month=label;else "
    "options.weekday=label;\n"
    "        result+=new "
    "Intl.DateTimeFormat(this.locale,options).format(time.toEpochDay()*86400000);\n"
    "      }else if(token==='xxx'){\n"
    "        const seconds=time.getOffset().z;const "
    "mins=Math.floor(Math.abs(seconds)/60);\n"
    "        "
    "result+=(seconds<0?'-':'+')+$pad(Math.floor(mins/60),2)+':'+$pad(mins%60,2);\n"
    "      }else if(/[A-Za-z]/.test(c))throw new Error('Unsupported date pattern: "
    "'+token);\n"
    "      else result+=token;\n"
    "    }\n"
    "    return result;\n"
    "  }\n"
    "}\n"
    "class $KWeekday {\n"
    "  value:number;\n"
    "  constructor(value:number){\n"
    "    if(value<1||value>7)throw new Error('DateTimeException');\n"
    "    this.value=value;\n"
    "  }\n"
    "  getDisplayName(style:string,locale:string):string{\n"
    "    const options:any={timeZone:'UTC',weekday:style};\n"
    "    return new "
    "Intl.DateTimeFormat(locale,options).format((this.value+3)*86400000);\n"
    "  }\n"
    "}\n"
    "function $kDayOfMonth(value:any):number{\n"
    "  if(value instanceof $Calendar||value instanceof $Zoned)return "
    "value.getDayOfMonth();\n"
    "  return value.dayOfMonth;\n"
    "}\n"
    "function $kInstantAt(value:any,offset:any):any{\n"
    "  if(value instanceof $Calendar&&offset instanceof $KSystemZone){\n"
    "    if(offset.fixed===null)throw new Error('Expected a fixed zone offset');\n"
    "    return value.toInstant(offset.fixed);\n"
    "  }\n"
    "  return value.toInstant(offset);\n"
    "}\n";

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

/* Scale by an exact integer ratio, avoiding an intermediate nanosecond
 * value that could exceed the portable Long range even for small results. */
static Text time_unit_conversion(Parser *p, Numeric *kind) {
  static const struct {
    Text constant, method;
    unsigned long long nanos;
  } units[] = {{"NANOSECONDS", "toNanos", 1},
               {"MICROSECONDS", "toMicros", 1000},
               {"MILLISECONDS", "toMillis", 1000000},
               {"SECONDS", "toSeconds", 1000000000},
               {"MINUTES", "toMinutes", 60000000000ULL},
               {"HOURS", "toHours", 3600000000000ULL},
               {"DAYS", "toDays", 86400000000000ULL}};

  size_t count = sizeof(units) / sizeof(units[0]);
  unsigned long long from = 0, to = 0;
  for (size_t i = 0; i < count; ++i) {
    if (take(p, units[i].constant)) {
      if (!at(p, ".")) {
        return fmt(p, "'%s'", units[i].constant);
      }
      from = units[i].nanos;
      break;
    }
  }
  if (!from || !take(p, ".")) {
    return NULL;
  }
  for (size_t i = 0; i < count; ++i) {
    if (take(p, units[i].method)) {
      to = units[i].nanos;
      break;
    }
  }
  if (!to || !take(p, "(")) {
    return NULL;
  }
  Text value = expr(p, 0);
  need(p, ")");
  *kind = WIDE_INTEGER;
  Text scale = from < to ? fmt(p, "Math.trunc(v/%llu)+0", to / from)
                         : fmt(p, "v*%llu", from / to);
  return fmt(
      p,
      "((v:number)=>{const r=%s;if(!Number.isSafeInteger(v)||"
      "!Number.isSafeInteger(r))throw new Error('TimeUnit outside safe integer range');"
      "return r;})(%s)",
      scale, value);
}

static Text kotlin_time_primary(Parser *p, Text n, Text owner, Numeric *kind) {
  Parser look = *p;
  if (!take(&look, ".")) {
    return NULL;
  }
  if (!has(p->locals, n) && !has(p->fields, n) && !lookup(p->source_types, n) &&
      (owner ? !strcmp(owner, "java.util.concurrent.TimeUnit")
             : (!strcmp(n, "TimeUnit") && has(p->wildcards, "java.util.concurrent.")) ||
                   (!strcmp(n, "java") && take(&look, "util") && take(&look, ".") &&
                    take(&look, "concurrent") && take(&look, ".") &&
                    take(&look, "TimeUnit") && take(&look, ".")))) {
    Text result = time_unit_conversion(&look, kind);
    if (result) {
      *p = look;
    }
    return result;
  }
  if ((owner ? !strcmp(owner, "java.lang.System") : !strcmp(n, "System")) &&
      take(&look, "currentTimeMillis")) {
    need(&look, "(");
    need(&look, ")");
    *p = look;
    *kind = WIDE_INTEGER;
    return "Date.now()";
  }
  if (!owner && !strcmp(n, "java") && take(&look, "time") && take(&look, ".")) {
    n = next(&look);
    owner = fmt(p, "java.time.%s", n);
    if (!take(&look, ".")) {
      return NULL;
    }
  }
  if ((owner && !strcmp(owner, "java.util.Locale")) ||
      (!owner && !strcmp(n, "Locale") && has(p->wildcards, "java.util."))) {
    if (take(&look, "ROOT")) {
      *p = look;
      return "'und'";
    }
    if (take(&look, "getDefault")) {
      need(&look, "(");
      need(&look, ")");
      *p = look;
      p->calendar = p->zoned_time = 1;
      return "$kDefaultLocale()";
    }
  }
  if (owner && !strcmp(owner, "java.time.format.ResolverStyle") &&
      take(&look, "STRICT")) {
    *p = look;
    return "'STRICT'";
  }
  if ((owner ? !strcmp(owner, "java.time.ZoneOffset")
             : p->time_star && !strcmp(n, "ZoneOffset")) &&
      take(&look, "UTC")) {
    *p = look;
    p->calendar = p->zoned_time = 1;
    return "new $KSystemZone('UTC')";
  }
  if ((owner ? !strcmp(owner, "java.time.LocalDateTime")
             : p->time_star && !strcmp(n, "LocalDateTime")) &&
      take(&look, "parse")) {
    *p = look;
    p->calendar = p->zoned_time = 1;
    return fmt(p, "$calendar('LocalDateTime','parse',%s)", arguments(p));
  }
  if ((owner ? !strcmp(owner, "java.time.DayOfWeek")
             : p->time_star && !strcmp(n, "DayOfWeek")) &&
      take(&look, "of")) {
    *p = look;
    p->zoned_time = p->calendar = 1;
    return fmt(p, "new $KWeekday(%s)", arguments(p));
  }
  if (owner ? !strcmp(owner, "java.time.format.TextStyle")
            : has(p->wildcards, "java.time.format.") && !strcmp(n, "TextStyle")) {
    Text style = take(&look, "FULL")     ? "'long'"
                 : take(&look, "SHORT")  ? "'short'"
                 : take(&look, "NARROW") ? "'narrow'"
                                         : NULL;
    if (style) {
      *p = look;
      return style;
    }
  }
  Text type = kotlin_time_type(&look, n, owner);
  if (!type) {
    return NULL;
  }
  if (!strcmp(type, "$KSystemZone") && take(&look, "of")) {
    *p = look;
    return fmt(p, "new $KSystemZone(%s)", arguments(p));
  }
  if (!strcmp(type, "$KInstant") && take(&look, "parse")) {
    *p = look;
    return fmt(p, "new $KInstant($calendar('Instant','parse',%s).toEpochMilli())",
               arguments(p));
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
  if (!strcmp(type, "$Calendar") && (at(&look, "MIDNIGHT") || at(&look, "NOON") ||
                                     at(&look, "MIN") || at(&look, "MAX"))) {
    Text field = next(&look);
    *p = look;
    return fmt(p, "$calendarLimit('LocalTime','%s')", field);
  }
  if (!strcmp(type, "$Calendar") &&
      (at(&look, "ofSecondOfDay") || at(&look, "ofNanoOfDay"))) {
    Text method = next(&look);
    *p = look;
    return fmt(p, "$calendar('LocalTime','%s',%s)", method, arguments(p));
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
  if (!strcmp(n, "offset") && !at(p, "(") && p->zoned_time) {
    return fmt(p, "$kOffset(%s)", x);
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
  if (!strcmp(n, "dayOfWeek")) {
    Parser look = *p;
    if (take(&look, ".") && at(&look, "getDisplayName")) {
      p->calendar = p->zoned_time = 1;
      return fmt(p, "new $KWeekday($kWeekday(%s))", x);
    }
  }
  if (!strcmp(n, "atStartOfDay") && at(p, "(")) {
    Parser look = *p;
    next(&look);
    if (!at(&look, ")")) {
      p->calendar = p->zoned_time = 1;
      return fmt(p, "$kAtZone(%s.atStartOfDay(),%s)", x, arguments(p));
    }
  }
  if (!strcmp(n, "toInstant") && at(p, "(") && !has(p->extensions, n)) {
    Parser probe = *p;
    next(&probe);
    if (!at(&probe, ")")) {
      p->calendar = p->zoned_time = 1;
      return fmt(p, "$kInstantAt(%s,%s)", x, arguments(p));
    }
  }
  if (!strcmp(n, "dayOfMonth") && !at(p, "(")) {
    p->calendar = p->zoned_time = 1;
    *kind = INTEGER;
    return fmt(p, "$kDayOfMonth(%s)", x);
  }
  if (!strcmp(n, "monthValue") && !at(p, "(") && !has(p->extensions, n)) {
    *kind = INTEGER;
    return fmt(p, "%s.getMonthValue()", x);
  }
  if (!strcmp(n, "toSecondOfDay") && at(p, "(")) {
    *kind = INTEGER;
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
