/* Static java.time factories. Instance methods share the same field and unit
 * objects used by the SDK enum registry. */
static const char *time_field_call(Java *j) {
  static const struct {
    const char *owner, *target;
  } entries[] = {{"java.time.temporal.ValueRange", "$range"},
                 {"java.time.temporal.TemporalAdjusters", "new $DateAdjuster"},
                 {"java.time.temporal.TemporalQueries", "new $TimeQuery"},
                 {"java.time.temporal.WeekFields", "new $WeekFields"},
                 {"java.time.chrono.ChronoPeriod", "$chronoBetween"},
                 {"java.time.chrono.ChronoLocalDate", "$chronoLocal"},
                 {"java.time.chrono.ChronoLocalDateTime", "$chronoLocal"},
                 {"java.time.Month", "$timeEnumOf"},
                 {"java.time.DayOfWeek", "$timeEnumOf"},
                 {"java.time.chrono.IsoEra", "$timeEnumOf"},
                 {"java.time.chrono.MinguoEra", "$timeEnumOf"},
                 {"java.time.chrono.ThaiBuddhistEra", "$timeEnumOf"},
                 {"java.time.chrono.HijrahEra", "$timeEnumOf"}};

  for (size_t i = 0; i < sizeof entries / sizeof entries[0]; i++) {
    Lexer look;
    const char *owner = entries[i].owner, *name = sdk_member(j, owner, &look);
    if (!name) {
      continue;
    }
    int week = i == 3 && (!strcmp(name, "ISO") || !strcmp(name, "SUNDAY_START"));
    if (!week && !token_is(&look, "(")) {
      continue;
    }
    if (i == 1 && !strcmp(name, "ofDateAdjuster")) {
      continue;
    }
    if (!week && i != 1 && i != 2 && strcmp(name, "of") && strcmp(name, "from") &&
        strcmp(name, "between")) {
      continue;
    }
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    j->calendar |= 1;
    if (week) {
      write_word(j, !strcmp(name, "ISO") ? "new $WeekFields($weekdays()[0],4)"
                                         : "new $WeekFields($weekdays()[6],1)");
      return owner;
    }
    write_word(j, entries[i].target);
    const char *tag = i == 1 || i == 2 ? name : i >= 5 ? strrchr(owner, '.') + 1 : NULL;
    argument_list(j, tag ? format(j, "'%s'", tag) : NULL);
    return owner;
  }
  return NULL;
}

/* ChronoField display name, base and range units, minimum, smallest and
 * largest maximum, then ChronoUnit duration seconds and nanos. Both tables
 * follow OpenJDK 21 values() order, as in the JVM enum table. */
static const char time_field_support[] =
    "const $fields:any[]=[ "
    "['NanoOfSecond','NANOS','SECONDS',0,999999999,999999999], "
    "['NanoOfDay','NANOS','DAYS',0,86399999999999,86399999999999], "
    "['MicroOfSecond','MICROS','SECONDS',0,999999,999999], "
    "['MicroOfDay','MICROS','DAYS',0,86399999999,86399999999], "
    "['MilliOfSecond','MILLIS','SECONDS',0,999,999], "
    "['MilliOfDay','MILLIS','DAYS',0,86399999,86399999], "
    "['SecondOfMinute','SECONDS','MINUTES',0,59,59], "
    "['SecondOfDay','SECONDS','DAYS',0,86399,86399], "
    "['MinuteOfHour','MINUTES','HOURS',0,59,59], "
    "['MinuteOfDay','MINUTES','DAYS',0,1439,1439], "
    "['HourOfAmPm','HOURS','HALF_DAYS',0,11,11], "
    "['ClockHourOfAmPm','HOURS','HALF_DAYS',1,12,12], "
    "['HourOfDay','HOURS','DAYS',0,23,23], "
    "['ClockHourOfDay','HOURS','DAYS',1,24,24], "
    "['AmPmOfDay','HALF_DAYS','DAYS',0,1,1], "
    "['DayOfWeek','DAYS','WEEKS',1,7,7], "
    "['AlignedDayOfWeekInMonth','DAYS','WEEKS',1,7,7], "
    "['AlignedDayOfWeekInYear','DAYS','WEEKS',1,7,7], "
    "['DayOfMonth','DAYS','MONTHS',1,28,31], "
    "['DayOfYear','DAYS','YEARS',1,365,366], "
    "['EpochDay','DAYS','FOREVER',-365243219162,365241780471,365241780471], "
    "['AlignedWeekOfMonth','WEEKS','MONTHS',1,4,5], "
    "['AlignedWeekOfYear','WEEKS','YEARS',1,53,53], "
    "['MonthOfYear','MONTHS','YEARS',1,12,12], "
    "['ProlepticMonth','MONTHS','FOREVER',-11999999988,11999999999,11999999999], "
    "['YearOfEra','YEARS','FOREVER',1,999999999,1000000000], "
    "['Year','YEARS','FOREVER',-999999999,999999999,999999999], "
    "['Era','ERAS','FOREVER',0,1,1], "
    "['InstantSeconds','SECONDS','FOREVER',-9223372036854775808,9223372036854775807,"
    "9223372036854775807], "
    "['OffsetSeconds','SECONDS','FOREVER',-64800,64800,64800], "
    "];const $units:any[]=[ "
    "['Nanos',0,1], "
    "['Micros',0,1000], "
    "['Millis',0,1000000], "
    "['Seconds',1,0], "
    "['Minutes',60,0], "
    "['Hours',3600,0], "
    "['HalfDays',43200,0], "
    "['Days',86400,0], "
    "['Weeks',604800,0], "
    "['Months',2629746,0], "
    "['Years',31556952,0], "
    "['Decades',315569520,0], "
    "['Centuries',3155695200,0], "
    "['Millennia',31556952000,0], "
    "['Eras',31556952000000000,0], "
    "['Forever',9223372036854775807,999999999], "
    "]; "
    "class $ValueRange{ "
    "a:number;b:number;c:number;d:number; "
    "constructor(a:number,b:number,c:number,d:number){if(a>b||c>d||b>d)throw new "
    "Error('IllegalArgumentException');this.a=a;this.b=b;this.c=c;this.d=d;} "
    "getMinimum():number{return this.a;}getLargestMinimum():number{return this.b;} "
    "getSmallestMaximum():number{return this.c;}getMaximum():number{return this.d;} "
    "isFixed():boolean{return this.a===this.b&&this.c===this.d;} "
    "isIntValue():boolean{return this.a>=-2147483648&&this.d<=2147483647;} "
    "isValidValue(v:number):boolean{return v>=this.a&&v<=this.d;} "
    "isValidIntValue(v:number):boolean{return "
    "this.isIntValue()&&this.isValidValue(v);} "
    "checkValidValue(v:number,f:any):number{if(!this.isValidValue(v))throw new "
    "Error('DateTimeException');return v;} "
    "checkValidIntValue(v:number,f:any):number{if(!this.isValidIntValue(v))throw new "
    "Error('DateTimeException');return v;} "
    "equals(r:any):boolean{return r instanceof "
    "$ValueRange&&this.a===r.a&&this.b===r.b&&this.c===r.c&&this.d===r.d;} "
    "hashCode():number{let "
    "lo=(this.a>>>0)+((this.b<<16)>>>0)+Math.floor(this.b/"
    "281474976710656)+Math.floor(this.c/4294967296)+Math.floor(this.d/65536);let "
    "hi=Math.floor(this.a/4294967296)+Math.floor(this.b/"
    "65536)+this.c+(this.d<<16)+Math.floor(lo/4294967296);return lo^hi;} "
    "toString():string{return String(this.a)+(this.a===this.b?'':'/'+this.b)+' - "
    "'+this.c+(this.c===this.d?'':'/'+this.d);}} "
    "function $range(...a:number[]):$ValueRange{let n=a.length;return new "
    "$ValueRange(a[0],n===4?a[1]:a[0],n===2?a[1]:a[n-2],a[n-1]);} "
    "function $chronoRange(c:any,f:any):$ValueRange{let "
    "r=f.range(),n=f.name(),s=c.shift;if(s===0)return r; "
    "if(n==='YEAR')return $range(r.a+s,r.d+s);if(n==='PROLEPTIC_MONTH')return "
    "$range(r.a+12*s,r.d+12*s); "
    "if(n==='YEAR_OF_ERA'){let lo=1000000000-s,hi=999999999+s;return "
    "$range(1,Math.min(lo,hi),Math.max(lo,hi));}return r;} "
    "function $refine(t:any,f:any):$ValueRange{if(!t.isSupported(f))throw new "
    "Error('UnsupportedTemporalTypeException');let n=f.name(); "
    "if(n==='DAY_OF_MONTH'){if(t.k==='MonthDay')return "
    "$range(1,$monthLength(2001,t.m),$monthLength(2000,t.m));return "
    "$range(1,t.lengthOfMonth());} "
    "if(n==='DAY_OF_YEAR')return "
    "$range(1,t.lengthOfYear());if(n==='ALIGNED_WEEK_OF_MONTH')return "
    "$range(1,t.lengthOfMonth()===28?4:5); "
    "if(n==='YEAR_OF_ERA'){let s=t.k==='EraDate'?t.c.shift:0;return "
    "$range(1,t.y>0?999999999+s:1000000000-s);} "
    "return t.k==='EraDate'?$chronoRange(t.c,f):f.range();} "
    "class $TimeQuery{ "
    "n:string;constructor(n:string){this.n=n;} "
    "queryFrom(t:any):any{let "
    "n=this.n;if(t.k==='ZonedDateTime'){if(n==='zone'||n==='zoneId')return "
    "t.zone;if(n==='chronology')return t.c;t=t.dt;}let "
    "k=t.k,date=k==='LocalDate'||k==='LocalDateTime'||k==='OffsetDateTime'||k="
    "=='EraDate'||k==='EraDateTime',clock=k==='EraDateTime'||k==='LocalTime'||k==='"
    "OffsetTime'||k==='LocalDateTime'||k==='"
    "OffsetDateTime'; "
    "if(n==='localDate')return "
    "date?t.asType('LocalDate'):null;if(n==='localTime')return "
    "clock?t.asType('LocalTime'):null; "
    "if(n==='offset'||n==='zone')return "
    "k==='OffsetDateTime'||k==='OffsetTime'||k==='ZoneOffset'?t.getOffset():null; "
    "if(n==='zoneId')return null; "
    "if(n==='chronology')return "
    "k==='EraDate'||k==='EraDateTime'?t.c:date||k==='Year'||k==='Month'||k==='"
    "YearMonth'||k==='MonthDay'?$"
    "isoChronology:null; "
    "if(n==='precision'){if(k==='MonthDay'||k==='ZoneOffset')return null;return "
    "$chronoUnit(clock||k==='Instant'?'NANOS':k==='Year'?'YEARS':k==='YearMonth'||k==='"
    "Month'?'MONTHS':date||k==='DayOfWeek'?'DAYS':'ERAS');} "
    "throw new Error('UnsupportedTemporalTypeException');}} "
    "class $DateAdjuster{ "
    "n:string;i:number;weekday:number; "
    "constructor(n:string,...a:any[]){this.n=n;this.i=a.length===2?a[0]:n==='"
    "lastInMonth'?-1:1;this.weekday=a.length?a[a.length-1].getValue():0;} "
    "adjustInto(t:any):any{let n=this.n;if(t.k==='EraDate')return "
    "t.c.wrap(this.adjustInto(t.iso)); "
    "if(n==='firstDayOfYear')return t.withDayOfYear(1);if(n==='lastDayOfYear')return "
    "t.withDayOfYear(t.lengthOfYear());if(n==='firstDayOfNextYear')return "
    "t.withDayOfYear(1).plusYears(1); "
    "if(n==='firstDayOfMonth')return "
    "t.withDayOfMonth(1);if(n==='lastDayOfMonth')return "
    "t.withDayOfMonth(t.lengthOfMonth());if(n==='firstDayOfNextMonth')return "
    "t.withDayOfMonth(1).plusMonths(1); "
    "let "
    "sign=n.startsWith('previous')?-1:1,delta=sign*(this.weekday-t.getDayOfWeek()."
    "getValue()); "
    "if(n.startsWith('previous')||n.startsWith('next'))return "
    "t.plusDays(sign*(delta===0&&!n.endsWith('OrSame')?7:(delta+7)%7)); "
    "let i=this.i;sign=i>=0?1:-1;let "
    "base=t.withDayOfMonth(sign===1?1:t.lengthOfMonth());return "
    "base.plusDays(sign*((7+sign*(this.weekday-base.getDayOfWeek().getValue()))%7+7*("
    "Math.abs(i)-1)));}} "
    "function $timeEnumOf(k:string,x:any):any{let v=typeof "
    "x==='number'?x:x.get($chronoField(k==='Month'?'MONTH_OF_YEAR':'DAY_OF_WEEK'));let "
    "a=k==='Month'?$months():k==='DayOfWeek'?$weekdays():k==='HijrahEra'?$hijrahEras():"
    "$eraValues(k==='IsoEra'?0:k==='MinguoEra'?-1:1);let "
    "i=v-(k==='Month'||k==='DayOfWeek'||k==='HijrahEra'?1:0);if(i<0||i>=a.length)throw "
    "new Error('DateTimeException');return a[i];} "
    "function $chronoLocal(k:string,t:any):any{let c=$chronologyFrom(t);return "
    "k==='ChronoLocalDate'?c.date(t):c.localDateTime(t);} "
    "function $chronoBetween(a:any,b:any):any{return a.until(b);} "
    "class $WeekFields{ "
    "first:any;min:number;constructor(first:any,min:number){if(min<1||min>7)throw new "
    "Error('IllegalArgumentException');this.first=first;this.min=min;} "
    "getFirstDayOfWeek():any{return "
    "this.first;}getMinimalDaysInFirstWeek():number{return this.min;} "
    "hashCode():number{return "
    "this.first.ordinal()*7+this.min;}equals(o:any):boolean{return o instanceof "
    "$WeekFields&&this.first===o.first&&this.min===o.min;} "
    "toString():string{return 'WeekFields['+this.first.name()+','+this.min+']';} "
    "dayOfWeek():any{return new $WeekField(this,'DayOfWeek');}weekOfMonth():any{return "
    "new $WeekField(this,'WeekOfMonth');} "
    "weekOfYear():any{return new "
    "$WeekField(this,'WeekOfYear');}weekOfWeekBasedYear():any{return new "
    "$WeekField(this,'WeekOfWeekBasedYear');} "
    "weekBasedYear():any{return new $WeekField(this,'WeekBasedYear');} "
    "index(day:number):number{return ((day+3-this.first.ordinal())%7+7)%7;} "
    "start(y:number,m:number):number{let "
    "day=$epoch(y,m,1),offset=this.index(day);return "
    "day-offset+(7-offset<this.min?7:0);} "
    "year(day:number,y:number):number{return "
    "day<this.start(y,1)?y-1:day>=this.start(y+1,1)?y+1:y;}} "
    "class $WeekField{ "
    "w:$WeekFields;n:string;constructor(w:$WeekFields,n:string){this.w=w;this.n=n;} "
    "name():string{return this.n;}toString():string{return "
    "this.n+'['+this.w.toString()+']';} "
    "isDateBased():boolean{return true;}isTimeBased():boolean{return false;} "
    "isSupportedBy(t:any):boolean{return t.isSupported($chronoField('EPOCH_DAY'));} "
    "getBaseUnit():any{return "
    "$chronoUnit(this.n==='DayOfWeek'?'DAYS':this.n==='WeekBasedYear'?'YEARS':'WEEKS');"
    "} "
    "getRangeUnit():any{return "
    "$chronoUnit(this.n==='DayOfWeek'?'WEEKS':this.n==='WeekOfMonth'?'MONTHS':this.n==="
    "'WeekBasedYear'?'FOREVER':'YEARS');} "
    "range():any{if(this.n==='DayOfWeek')return "
    "$range(1,7);if(this.n==='WeekOfMonth')return "
    "$range(0,1,4,6);if(this.n==='WeekOfYear')return "
    "$range(0,1,52,54);if(this.n==='WeekBasedYear')return "
    "$chronoField('YEAR').range();return $range(1,52,53);} "
    "rangeRefinedBy(t:any):any{let "
    "day=t.toEpochDay(),d=$dateEPOCH.plusDays(day),y=d.y;if(this.n==='"
    "WeekOfWeekBasedYear'){y=this.w.year(day,y);return "
    "$range(1,(this.w.start(y+1,1)-this.w.start(y,1))/7);} "
    "if(this.n==='WeekOfMonth'||this.n==='WeekOfYear'){let "
    "m=this.n==='WeekOfMonth'?d.m:1,begin=$epoch(y,m,1),start=this.w.start(y,m),length="
    "this.n==='WeekOfMonth'?d.lengthOfMonth():d.lengthOfYear();return "
    "$range(1+Math.floor((begin-start)/7),1+Math.floor((begin+length-1-start)/"
    "7));}return this.range();} "
    "getFrom(t:any):number{let "
    "day=t.toEpochDay(),d=$dateEPOCH.plusDays(day);if(this.n==='DayOfWeek')return "
    "this.w.index(day)+1;let y=this.w.year(day,d.y);if(this.n==='WeekBasedYear')return "
    "y;let "
    "start=this.w.start(this.n==='WeekOfWeekBasedYear'?y:d.y,this.n==='WeekOfMonth'?d."
    "m:1);return Math.floor((day-start)/7)+1;} "
    "adjustInto(t:any,v:number):any{this.range().checkValidValue(v,this);let "
    "change=v-this.getFrom(t);if(this.n==='WeekBasedYear'){let "
    "day=t.toEpochDay(),week=this.w.weekOfWeekBasedYear().getFrom(t),max=(this.w.start("
    "v+1,1)-this.w.start(v,1))/7;return "
    "t.plusDays(this.w.start(v,1)+(Math.min(week,max)-1)*7+this.w.index(day)-day);}"
    "return t.plusDays(change*(this.n==='DayOfWeek'?1:7));}} ";
