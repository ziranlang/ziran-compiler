#include "chronology.h"
#include "hijrah.h"
#include "japanese_time.h"
#include "zoned_time.h"
#include "util_time.h"
#include "time_fields.h"

/* java.time immutable components. Keep seconds and nanos separate to preserve
 * nanosecond differences across day and offset boundaries. */
static const char *calendar_call(Java *j) {
  if (j->l.token.kind != TOK_NAME ||
      (!token_is(&j->l, "java") && !token_is(&j->l, "new") &&
       !lookup(j->declared_types, j->l.token.text))) {
    return NULL;
  }
  const char *util = util_time_call(j);
  if (util || token_is(&j->l, "new")) {
    return util;
  }
  const char *zoned = zoned_time_call(j);
  if (zoned) {
    return zoned;
  }
  const char *field = time_field_call(j);
  if (field) {
    return field;
  }
  const char *lunar = hijrah_call(j);
  if (lunar) {
    return lunar;
  }
  const char *jp = japanese_call(j);
  if (jp) {
    return jp;
  }
  const char *chrono = chronology_call(j);
  if (chrono) {
    return chrono;
  }
  for (int period = 0; period < 2; period++) {
    Lexer look;
    const char *owner = period ? "java.time.Period" : "java.time.Duration";
    const char *name = sdk_member(j, owner, &look);
    if (!name) {
      continue;
    }
    if (!strcmp(name, "ZERO")) {
      while (j->l.token.start < look.token.start) {
        next(j);
      }
      j->amounts = 1;
      j->calendar |= 1;
      write_word(j, period ? "$zeroPeriod" : "$zeroDuration");
      return owner;
    }
    if (!token_is(&look, "(")) {
      continue;
    }
    int common = !strcmp(name, "parse") || !strcmp(name, "of") ||
                 !strcmp(name, "between") || !strcmp(name, "ofDays") ||
                 !strcmp(name, "from");
    int extra = period ? (!strcmp(name, "ofWeeks") || !strcmp(name, "ofMonths") ||
                          !strcmp(name, "ofYears"))
                       : (!strcmp(name, "ofHours") || !strcmp(name, "ofSeconds") ||
                          !strcmp(name, "ofMinutes") || !strcmp(name, "ofMillis") ||
                          !strcmp(name, "ofNanos"));
    if (!common && !extra) {
      continue;
    }
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    j->amounts = 1;
    j->calendar |= 1;
    write_word(j, period ? "$period" : "$duration");
    argument_list(j, format(j, "'%s'", name));
    return owner;
  }
  const char *types[] = {"Year",       "YearMonth",     "MonthDay",   "LocalDate",
                         "LocalTime",  "LocalDateTime", "OffsetTime", "OffsetDateTime",
                         "ZoneOffset", "Instant",       NULL};
  for (int i = 0; types[i]; i++) {
    Lexer look;
    const char *owner = format(j, "java.time.%s", types[i]);
    const char *name = sdk_member(j, owner, &look);
    if (name && i >= 4 &&
        (!strcmp(name, "MIN") || !strcmp(name, "MAX") ||
         (i == 4 && (!strcmp(name, "NOON") || !strcmp(name, "MIDNIGHT"))) ||
         (i == 8 && !strcmp(name, "UTC")) || (i == 9 && !strcmp(name, "EPOCH")))) {
      while (j->l.token.start < look.token.start) {
        next(j);
      }
      j->calendar |= 1;
      write_word(j, format(j, "$calendarLimit('%s','%s')", types[i], name));
      return owner;
    }
    if (name && i == 3 &&
        (!strcmp(name, "MIN") || !strcmp(name, "MAX") || !strcmp(name, "EPOCH"))) {
      while (j->l.token.start < look.token.start) {
        next(j);
      }
      j->calendar |= 1;
      write_word(j, format(j, "$date%s", name));
      return owner;
    }
    if (!token_is(&look, "(")) {
      continue;
    }
    if (name && i == 0 && !strcmp(name, "isLeap")) {
      while (j->l.token.start < look.token.start) {
        next(j);
      }
      j->calendar |= 1;
      write_word(j, "$isLeap");
      arguments(j);
      return "boolean";
    }
    if (!name || (strcmp(name, "now") && strcmp(name, "ofEpochMilli") &&
                  strcmp(name, "ofInstant") && strcmp(name, "parse") &&
                  strcmp(name, "ofTotalSeconds") && strcmp(name, "ofEpochSecond") &&
                  strcmp(name, "ofHoursMinutesSeconds") && strcmp(name, "of") &&
                  strcmp(name, "from") && strcmp(name, "ofEpochDay") &&
                  strcmp(name, "ofNanoOfDay") && strcmp(name, "ofSecondOfDay") &&
                  strcmp(name, "ofYearDay") && strcmp(name, "ofHours") &&
                  strcmp(name, "ofHoursMinutes"))) {
      continue;
    }
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    if (i == 9 && (!strcmp(name, "ofEpochMilli") || !strcmp(name, "ofEpochSecond"))) {
      j->calendar |= JAVA_EPOCH_INSTANT;
      write_word(j, !strcmp(name, "ofEpochMilli") ? "$instantMillis" : "$instant");
      arguments(j);
      return owner;
    }
    j->calendar |= 1;
    write_word(j, "$calendar");
    argument_list(j, format(j, "'%s','%s'", types[i], name));
    return owner;
  }
  return NULL;
}

static const char calendar_text[] =
    "function $pad(v:number,n:number):string {let "
    "s=String(v);while(s.length<n)s='0'+s;return s;} "
    "function $isoYear(y:number):string{return "
    "y<0?'-'+$pad(-y,4):y>9999?'+'+y:$pad(y,4);} "
    "function $fraction(n:number):string{return n===0?'':'.'+(n%1000000===0?"
    "$pad(n/1000000,3):n%1000===0?$pad(n/1000,6):$pad(n,9));} ";

static const char calendar_fields[] =
    "function $isLeap(y:number):boolean{return y%4===0&&(y%100!==0||y%400===0);} "
    "function $monthNumber(m:any):number{return typeof m==='number'?m:m.ordinal()+1;} "
    "class $Calendar { format(f:any):string{return f.format(this);} "
    "k:string;y:number;m:number;d:number;s:number;n:number;z:number; "
    "constructor(k:string,y:number,m:number,d:number,s:number,n:number,z:number){ "
    "if(Math.abs(y)>(k==='Instant'?1000000000:999999999)||m<1||m>12||d<1||d>$"
    "monthLength(y,m)||s<0||s>=86400||n<0||"
    "n>=1000000000||z< -64800||z>64800)throw new Error('DateTimeException'); "
    "this.k=k;this.y=y;this.m=m;this.d=d;this.s=s;this.n=n;this.z=z;} "
    /* Kotlin reads these accessors as properties. */
    "get year():number{return this.getYear();} "
    "get hour():number{return this.getHour();} "
    "get minute():number{return this.getMinute();} "
    "get second():number{return this.getSecond();} "
    "get nano():number{return this.getNano();} "
    "getYear():number{return this.y;}getValue():number{return "
    "this.y;}getMonthValue():number{return this.m;}getDayOfMonth():number{return "
    "this.d;} "
    "getDayOfYear():number{return "
    "this.toEpochDay()-$epoch(this.y,1,1)+1;}isLeap():boolean{return "
    "$monthLength(this.y,2)===29;}isLeapYear():boolean{return this.isLeap();} "
    "length():number{return this.isLeap()?366:365;}lengthOfYear():number{return "
    "this.length();}lengthOfMonth():number{return $monthLength(this.y,this.m);} "
    "getHour():number{return (this.s/3600)|0;}getMinute():number{return "
    "((this.s/60)|0)%60;}getSecond():number{return this.s%60;}getNano():number{return "
    "this.n;} "
    "toEpochDay():number{return "
    "$epoch(this.y,this.m,this.d);}toSecondOfDay():number{return "
    "this.s;}toNanoOfDay():number{return this.s*1000000000+this.n;} "
    "toEpochSecond(other?:$Calendar,zone?:$Calendar):number{ "
    "let "
    "date=other!==undefined&&(this.k==='LocalTime'||this.k==='OffsetTime')?other:this; "
    "let clock=this.k==='LocalDate'&&other!==undefined?other:this; "
    "return "
    "date.toEpochDay()*86400+clock.s-(zone===undefined?(this.k==='LocalDateTime'&&"
    "other!==undefined?other.z:this.z):zone.z);} ";

static const char calendar_epoch[] =
    "getEpochSecond():number{return this.toEpochSecond();} "
    "toEpochMilli():number{return "
    "this.toEpochSecond()*1000+Math.floor(this.n/1000000);} "
    "plusMillis(ms:number):$Calendar{return "
    "this.plusSeconds((ms-ms%1000)/1000).plusNanos(ms%1000*1000000);} "
    "minusMillis(ms:number):$Calendar{return this.plusMillis(-ms);} ";

static const char calendar_zones[] =
    "toInstant(offset?:$Calendar):$Calendar{if(this.k==='Instant')return this;return "
    "this.asType('Instant').minusSeconds(offset===undefined?this.z:offset.z);} "
    "getTotalSeconds():number{return this.z;} "
    "getId():string{return this.toString();}normalized():$Calendar{return this;} "
    "asType(k:string):$Calendar {const clock=k==='LocalTime'||k==='OffsetTime';const "
    "date=k==='LocalDate'||k==='Year'||k==='YearMonth'||k==='MonthDay';return new "
    "$Calendar(k,clock||k==='MonthDay'?2000:this.y,clock||k==='Year'?1:this.m,clock||k="
    "=='Year'||k==='YearMonth'?1:this.d,date?0:this.s,date?0:this.n,k==='OffsetTime'||"
    "k==='OffsetDateTime'?this.z:0);} "
    "toLocalDate():$Calendar{return "
    "this.asType('LocalDate');}toLocalTime():$Calendar{return "
    "this.asType('LocalTime');}toLocalDateTime():$Calendar{return "
    "this.asType('LocalDateTime');}toOffsetTime():$Calendar{return "
    "this.asType('OffsetTime');} "
    "getOffset():$Calendar{return new $Calendar('ZoneOffset',2000,1,1,0,0,this.z);} "
    "withOffsetSameLocal(z:$Calendar):$Calendar{return new "
    "$Calendar(this.k,this.y,this.m,this.d,this.s,this.n,z.z);} "
    "withOffsetSameInstant(z:$Calendar):$Calendar{return "
    "this.withOffsetSameLocal(z).plusSeconds(z.z-this.z);} "
    "atOffset(z:$Calendar):$Calendar{if(this.k==='Instant')return "
    "this.plusSeconds(z.z).asType('LocalDateTime').atOffset(z);return new "
    "$Calendar(this.k==='LocalTime'?'OffsetTime':'OffsetDateTime',this.y,this.m,this.d,"
    "this.s,this.n,z.z);} "
    "atDate(d:$Calendar):$Calendar{return new "
    "$Calendar(this.k==='OffsetTime'?'OffsetDateTime':'LocalDateTime',d.y,d.m,d.d,this."
    "s,this.n,this.z);} "
    "atTime(...a:any[]):$Calendar{const "
    "t=a.length===1?a[0]:$makeTime('LocalTime',a);return t.atDate(this);} "
    "atStartOfDay(z?:any):any{let t=this.asType('LocalDateTime');return "
    "z===undefined?t:t.atZone(z);} "
    "atZone(z:any):any{return "
    "$zoned(this,z,$isoChronology);}atZoneSameInstant(z:any):any{return "
    "this.toInstant().atZone(z);}atZoneSimilarLocal(z:any):any{return "
    "this.toLocalDateTime().atZone(z);}toZonedDateTime():any{return "
    "$fromZoned(this,$isoChronology);}getRules():any{return new $FixedRules(this);} "
    "atEndOfMonth():$Calendar{return this.atDay(this.lengthOfMonth());} "
    "atMonth(m:any):$Calendar{return new "
    "$Calendar('YearMonth',this.y,$monthNumber(m),1,0,0,0);} "
    "atMonthDay(md:$Calendar):$Calendar{return md.atYear(this.y);} "
    "isValidMonthDay(md:any):boolean{return md!=null&&md.isValidYear(this.y);} "
    "isValidDay(d:number):boolean{return d>=1&&d<=this.lengthOfMonth();} "
    "getMonth():any{return $months()[this.m-1];} "
    "getDayOfWeek():any{return $weekdays()[((this.toEpochDay()+3)%7+7)%7];} "
    "getEra():any{return $isoChronology.eraOf(this.y>0?1:0);} "
    "getChronology():$Chronology{return $isoChronology;} ";

static const char calendar_hash[] =
    "hashCode():number{if(this.k==='Instant')return "
    "$instantHash(this.toEpochSecond(),this.n);"
    "if(this.k==='Year')return "
    "this.y;if(this.k==='MonthDay')return "
    "(this.m<<6)+this.d; "
    "if(this.k==='YearMonth')return this.y^(this.m<<27); "
    "if(this.k==='ZoneOffset')return this.z; "
    "let day=(this.y&-2048)^((this.y<<11)+(this.m<<6)+this.d); "
    "if(this.k==='LocalDate')return day; "
    "let nano=this.toNanoOfDay(),clock=nano^Math.floor(nano/4294967296); "
    "if(this.k==='LocalTime'||this.k==='OffsetTime')return clock^this.z; "
    "return day^clock^this.z;} ";

static const char calendar_dates[] =
    "atDay(d:number):$Calendar{return this.k==='Year'?$yearDay(this.y,d):new "
    "$Calendar('LocalDate',this.y,this.m,d,0,0,0);} "
    "isValidYear(y:number):boolean{return this.d<=$monthLength(y,this.m);} "
    "atYear(y:number):$Calendar{return this.asType('LocalDate').withYear(y);} ";

static const char calendar_arithmetic[] =
    "adjusted(y:number,m:number):$Calendar{const end=$monthLength(y,m);return new "
    "$Calendar(this.k,y,m,this.d>end?end:this.d,this.s,this.n,this.z);} "
    "withYear(y:number):$Calendar{return "
    "this.adjusted(y,this.m);}withMonth(m:number):$Calendar{return "
    "this.adjusted(this.y,m);} "
    "withDayOfMonth(d:number):$Calendar{return new "
    "$Calendar(this.k,this.y,this.m,d,this.s,this.n,this.z);} "
    "withDayOfYear(d:number):$Calendar{if(d<1||d>this.length())throw new "
    "Error('DateTimeException');return this.plusDays(d-this.getDayOfYear());} "
    "withHour(h:number):$Calendar{return new "
    "$Calendar(this.k,this.y,this.m,this.d,h*3600+this.s%3600,this.n,this.z);} "
    "withMinute(m:number):$Calendar{if(m<0||m>59)throw new "
    "Error('DateTimeException');return this.plusMinutes(m-this.getMinute());} "
    "withSecond(s:number):$Calendar{if(s<0||s>59)throw new "
    "Error('DateTimeException');return this.plusSeconds(s-this.getSecond());} "
    "withNano(n:number):$Calendar{return new "
    "$Calendar(this.k,this.y,this.m,this.d,this.s,n,this.z);} "
    "plusYears(v:number):$Calendar{return this.withYear(this.y+v);} "
    "plusMonths(v:number):$Calendar{const total=this.m-1+v;const "
    "month=((total%12)+12)%12;return this.adjusted(this.y+(total-month)/12,month+1);} "
    "plusWeeks(v:number):$Calendar{return this.plusDays(v*7);} "
    "plusDays(v:number):$Calendar{const date=$civil(this.toEpochDay()+v);const "
    "md=((date%10000)+10000)%10000;return new "
    "$Calendar(this.k,(date-md)/10000,(md/100)|0,md%100,this.s,this.n,this.z);} "
    "plusHours(v:number):$Calendar{return "
    "this.plusSeconds(v*3600);}plusMinutes(v:number):$Calendar{return "
    "this.plusSeconds(v*60);} "
    "plusSeconds(v:number):$Calendar{const total=this.s+v;const "
    "s=((total%86400)+86400)%86400;const "
    "d=this.k==='LocalTime'||this.k==='OffsetTime'?this:this.plusDays((total-s)/"
    "86400);return new $Calendar(this.k,d.y,d.m,d.d,s,this.n,this.z);} "
    "plusNanos(v:number):$Calendar{const total=this.n+v;const "
    "n=((total%1000000000)+1000000000)%1000000000;return "
    "this.plusSeconds((total-n)/1000000000).withNano(n);} "
    "minusYears(v:number):$Calendar{return this.plusYears(-v);} "
    "minusMonths(v:number):$Calendar{return this.plusMonths(-v);} "
    "minusWeeks(v:number):$Calendar{return this.plusWeeks(-v);} "
    "minusDays(v:number):$Calendar{return this.plusDays(-v);} "
    "minusHours(v:number):$Calendar{return this.plusHours(-v);} "
    "minusMinutes(v:number):$Calendar{return this.plusMinutes(-v);} "
    "minusSeconds(v:number):$Calendar{return this.plusSeconds(-v);} "
    "minusNanos(v:number):$Calendar{return this.plusNanos(-v);} ";

static const char calendar_temporal[] =
    "query(q:any):any{return q.queryFrom(this);}range(f:any):any{return f instanceof "
    "$WeekField?f.rangeRefinedBy(this):$refine(this,f);} "
    "isSupported(f:any):boolean{if(f==null)return false;if(f instanceof "
    "$WeekField)return f.isSupportedBy(this);const "
    "n=f.name(),k=this.k;if(k==='Instant')return "
    "['INSTANT_SECONDS','NANO_OF_SECOND','MICRO_OF_SECOND','MILLI_OF_SECOND','NANOS','"
    "MICROS','MILLIS','SECONDS','MINUTES','HOURS','HALF_DAYS','DAYS'].indexOf(n)>=0; "
    "const "
    "year=k==='Year'||k==='YearMonth',md=k==='MonthDay',date=k==='LocalDate'||k==='"
    "LocalDateTime'||k==='OffsetDateTime',time=k==='LocalTime'||k==='OffsetTime'||k==='"
    "LocalDateTime'||k==='OffsetDateTime'; "
    "if(n==='OFFSET_SECONDS')return "
    "k==='OffsetTime'||k==='OffsetDateTime'||k==='ZoneOffset';if(n==='INSTANT_SECONDS')"
    "return k==='OffsetDateTime'; "
    "if(n==='MONTH_OF_YEAR')return "
    "md||date||k==='YearMonth';if(n==='DAY_OF_MONTH')return md||date; "
    "if(n==='MONTHS'||n==='PROLEPTIC_MONTH')return k==='YearMonth'||date; "
    "if(['YEAR','YEAR_OF_ERA','ERA','YEARS','DECADES','CENTURIES','MILLENNIA','ERAS']."
    "indexOf(n)>=0)return year||date; "
    "if(['DAY_OF_WEEK','ALIGNED_DAY_OF_WEEK_IN_MONTH','ALIGNED_DAY_OF_WEEK_IN_YEAR','"
    "DAY_OF_YEAR','EPOCH_DAY','ALIGNED_WEEK_OF_MONTH','ALIGNED_WEEK_OF_YEAR','DAYS','"
    "WEEKS'].indexOf(n)>=0)return date; "
    "return "
    "time&&['NANOS','MICROS','MILLIS','SECONDS','MINUTES','HOURS','HALF_DAYS','NANO_OF_"
    "SECOND','NANO_OF_DAY','MICRO_OF_SECOND','MICRO_OF_DAY','MILLI_OF_SECOND','MILLI_"
    "OF_DAY','SECOND_OF_MINUTE','SECOND_OF_DAY','MINUTE_OF_HOUR','MINUTE_OF_DAY','HOUR_"
    "OF_AMPM','CLOCK_HOUR_OF_AMPM','HOUR_OF_DAY','CLOCK_HOUR_OF_DAY','AMPM_OF_DAY']."
    "indexOf(n)>=0;} "
    "getLong(f:any):number{if(f instanceof $WeekField)return "
    "f.getFrom(this);if(!this.isSupported(f))throw new "
    "Error('UnsupportedTemporalTypeException');let n=f.name(); "
    "if(n==='YEAR')return this.y;if(n==='YEAR_OF_ERA')return "
    "this.y>0?this.y:1-this.y;if(n==='ERA')return this.y>0?1:0; "
    "if(n==='MONTH_OF_YEAR')return this.m;if(n==='PROLEPTIC_MONTH')return "
    "this.y*12+this.m-1;if(n==='DAY_OF_MONTH')return this.d; "
    "if(n==='EPOCH_DAY')return this.toEpochDay();if(n==='DAY_OF_WEEK')return "
    "((this.toEpochDay()+3)%7+7)%7+1;if(n==='DAY_OF_YEAR')return this.getDayOfYear(); "
    "if(n==='ALIGNED_WEEK_OF_YEAR')return "
    "1+(((this.getDayOfYear()-1)/7)|0);if(n==='ALIGNED_WEEK_OF_MONTH')return "
    "1+(((this.d-1)/7)|0); "
    "if(n==='ALIGNED_DAY_OF_WEEK_IN_MONTH')return "
    "(this.d-1)%7+1;if(n==='ALIGNED_DAY_OF_WEEK_IN_YEAR')return "
    "(this.getDayOfYear()-1)%7+1; "
    "if(n==='OFFSET_SECONDS')return this.z;if(n==='INSTANT_SECONDS')return "
    "this.toEpochSecond(); "
    "if(n==='HOUR_OF_DAY')return this.getHour();if(n==='CLOCK_HOUR_OF_DAY')return "
    "this.getHour()||24;if(n==='HOUR_OF_AMPM')return "
    "this.getHour()%12;if(n==='CLOCK_HOUR_OF_AMPM')return "
    "this.getHour()%12||12;if(n==='AMPM_OF_DAY')return this.getHour()<12?0:1; "
    "if(n==='MINUTE_OF_HOUR')return this.getMinute();if(n==='MINUTE_OF_DAY')return "
    "(this.s/60)|0;if(n==='SECOND_OF_MINUTE')return "
    "this.getSecond();if(n==='SECOND_OF_DAY')return this.s; "
    "if(n==='NANO_OF_SECOND')return this.n;if(n==='NANO_OF_DAY')return "
    "this.toNanoOfDay();if(n==='MICRO_OF_SECOND')return "
    "(this.n/1000)|0;if(n==='MICRO_OF_DAY')return this.s*1000000+((this.n/1000)|0); "
    "if(n==='MILLI_OF_SECOND')return (this.n/1000000)|0;if(n==='MILLI_OF_DAY')return "
    "this.s*1000+((this.n/1000000)|0);throw new "
    "Error('UnsupportedTemporalTypeException');} "
    "get(f:any):number{if(['EPOCH_DAY','PROLEPTIC_MONTH','NANO_OF_DAY','MICRO_OF_DAY','"
    "INSTANT_SECONDS'].indexOf(f.name())>=0)throw new "
    "Error('UnsupportedTemporalTypeException');return this.getLong(f);} "
    "plus(v:any,u?:any):$Calendar{if(u===undefined)return "
    "v.addTo(this);if(!this.isSupported(u))throw new "
    "Error('UnsupportedTemporalTypeException');const n=u.name(); "
    "if(n==='YEARS')return this.plusYears(v);if(n==='DECADES')return "
    "this.plusYears(v*10);if(n==='CENTURIES')return "
    "this.plusYears(v*100);if(n==='MILLENNIA')return this.plusYears(v*1000); "
    "if(n==='MONTHS')return this.plusMonths(v);if(n==='WEEKS')return "
    "this.plusWeeks(v);if(n==='DAYS')return this.plusDays(v);if(n==='HALF_DAYS')return "
    "this.plusHours(v*12);if(n==='HOURS')return "
    "this.plusHours(v);if(n==='MINUTES')return "
    "this.plusMinutes(v);if(n==='SECONDS')return this.plusSeconds(v); "
    "if(n==='NANOS')return this.plusNanos(v);if(n==='MICROS')return "
    "this.plusNanos(v*1000);if(n==='MILLIS')return this.plusNanos(v*1000000);throw new "
    "Error('UnsupportedTemporalTypeException');} "
    "minus(v:any,u?:any):$Calendar{return "
    "u===undefined?v.subtractFrom(this):this.plus(-v,u);} "
    "with(f:any,v?:number):$Calendar{if(this.k==='MonthDay'&&v===undefined&&typeof "
    "f.ordinal==='function')return "
    "this.withMonth(f.ordinal()+1);if(v===undefined)return f.adjustInto(this);if(f "
    "instanceof $WeekField)return f.adjustInto(this,v);f.checkValidValue(v);const "
    "cur=this.getLong(f),n=f.name();if(cur===v)return "
    "this;if(n==='DAY_OF_WEEK'||n==='ALIGNED_DAY_OF_WEEK_IN_YEAR'||n==='ALIGNED_DAY_OF_"
    "WEEK_IN_MONTH')return this.plusDays(v-cur); "
    "if(n==='ALIGNED_WEEK_OF_YEAR'||n==='ALIGNED_WEEK_OF_MONTH')return "
    "this.plusWeeks(v-cur);if(n==='ERA')return "
    "this.withYear(1-this.y);if(n==='YEAR_OF_ERA')return "
    "this.withYear(this.y>0?v:1-v); "
    "if(n==='INSTANT_SECONDS')return "
    "this.plusSeconds(v-cur);if(n==='MICRO_OF_SECOND')return "
    "this.withNano(v*1000);if(n==='MILLI_OF_SECOND')return this.withNano(v*1000000); "
    "if(n==='YEAR')return this.withYear(v);if(n==='MONTH_OF_YEAR'){if(v<1||v>12)throw "
    "new Error('DateTimeException');return "
    "this.withMonth(v);}if(n==='DAY_OF_MONTH')return "
    "this.withDayOfMonth(v);if(n==='DAY_OF_YEAR')return "
    "this.withDayOfYear(v);if(n==='EPOCH_DAY')return "
    "this.plusDays(v-cur);if(n==='PROLEPTIC_MONTH')return this.plusMonths(v-cur); "
    "if(n==='NANO_OF_DAY'||n==='MICRO_OF_DAY'||n==='MILLI_OF_DAY'){let "
    "nano=v*(n==='NANO_OF_DAY'?1:n==='MICRO_OF_DAY'?1000:1000000);return "
    "this.plusNanos(nano-this.toNanoOfDay());} "
    "if(n==='SECOND_OF_DAY')return "
    "this.plusSeconds(v-cur);if(n==='MINUTE_OF_DAY')return this.plusMinutes(v-cur); "
    "if(n==='AMPM_OF_DAY')return "
    "this.plusHours((v-cur)*12);if(n==='HOUR_OF_AMPM')return this.plusHours(v-cur); "
    "if(n==='CLOCK_HOUR_OF_AMPM')return "
    "this.plusHours(v%12-cur%12);if(n==='CLOCK_HOUR_OF_DAY')return "
    "this.withHour(v%24); "
    "if(n==='HOUR_OF_DAY')return this.withHour(v);if(n==='MINUTE_OF_HOUR')return "
    "this.withMinute(v);if(n==='SECOND_OF_MINUTE')return "
    "this.withSecond(v);if(n==='NANO_OF_SECOND')return "
    "this.withNano(v);if(n==='OFFSET_SECONDS')return this.withOffsetSameLocal(new "
    "$Calendar('ZoneOffset',2000,1,1,0,0,v));throw new "
    "Error('UnsupportedTemporalTypeException');} "
    "adjustInto(t:$Calendar):$Calendar{if(this.k==='Instant'){if(t.k==='Instant')"
    "return this;if(t.k==='OffsetDateTime')return this.atOffset(t.getOffset());throw "
    "new Error('UnsupportedTemporalTypeException');}if(this.k==='Year')return "
    "t.withYear(this.y);if(this.k==='YearMonth')return "
    "t.adjusted(this.y,this.m);if(this.k==='MonthDay')return "
    "t.withMonth(this.m).withDayOfMonth(this.atYear(t.y).d);if(this.k==='ZoneOffset')"
    "return t.withOffsetSameLocal(this); "
    "let d=this.k==='LocalTime'||this.k==='OffsetTime'?t:this;let "
    "h=this.k==='LocalDate'?t:this;return new "
    "$Calendar(t.k,d.y,d.m,d.d,h.s,h.n,this.k==='OffsetTime'||this.k==='OffsetDateTime'"
    "?this.z:t.z);} "
    "truncatedTo(u:any):$Calendar{const n=u.name();if(n==='NANOS')return "
    "this;if(n==='MICROS')return "
    "this.withNano(this.n-this.n%1000);if(n==='MILLIS')return "
    "this.withNano(this.n-this.n%1000000);const "
    "step=n==='DAYS'?86400:n==='HALF_DAYS'?43200:n==='HOURS'?3600:n==='MINUTES'?60:n==="
    "'SECONDS'?1:0;if(!step)throw new Error('UnsupportedTemporalTypeException');return "
    "this.minusSeconds(this.s%step).withNano(0);} "
    "until(t:any,u?:any):any{if(u===undefined)return "
    "$period('between',this,t.asType('LocalDate'));if(!this.isSupported(u))throw new "
    "Error('UnsupportedTemporalTypeException');const "
    "n=u.name();if(this.k==='OffsetDateTime'||this.k==='OffsetTime')t=t."
    "withOffsetSameInstant(this); "
    "let "
    "days=t.toEpochDay()-this.toEpochDay(),sec=t.s-this.s,nano=t.n-this.n;const "
    "diff=sec||nano; "
    "if($androidLibcore&&this.k==='Instant'&&n==='MILLIS')return "
    "t.toEpochMilli()-this.toEpochMilli(); "
    "if(n==='NANOS'||n==='MICROS'||n==='MILLIS'||n==='SECONDS'||n==='MINUTES'||n==='"
    "HOURS'||n==='HALF_DAYS'){const "
    "scale=n==='NANOS'?1:n==='MICROS'?1000:n==='MILLIS'?1000000:n==='SECONDS'?"
    "1000000000:n==='MINUTES'?60000000000:n==='HOURS'?3600000000000:43200000000000;"
    "let whole=days*86400+sec;if(whole>0&&nano<0){whole--;nano+=1000000000;}else "
    "if(whole<0&&nano>0){whole++;nano-=1000000000;}const "
    "total=scale>=1000000000?whole/(scale/1000000000):whole*(1000000000/"
    "scale)+(nano-nano%scale)/scale;return total-total%1;} "
    "let "
    "end=t;if(days>0&&diff<0){days--;end=t.minusDays(1);}if(days<0&&diff>0){days++;end="
    "t.plusDays(1);}if(n==='DAYS')return days;if(n==='WEEKS')return (days/7)|0; "
    "let "
    "months=(end.y-this.y)*12+end.m-this.m;if(months>0&&end.d<this.d)months--;if("
    "months<0&&end.d>this.d)months++;if(n==='MONTHS')return months;const "
    "years=(months/12)|0;if(n==='YEARS')return years;if(n==='DECADES')return "
    "(years/10)|0;if(n==='CENTURIES')return (years/100)|0;if(n==='MILLENNIA')return "
    "(years/1000)|0;throw new Error('UnsupportedTemporalTypeException');} ";

static const char calendar_comparison[] =
    /* Instants store normalized UTC fields. Compare in calendar order without
     * converting either date to an epoch day. Java compareTo returns the raw
     * nanosecond difference within a second, unlike the timeline comparator. */
    "compareInstant(b:$Calendar):number{const diff=this.k==='Instant'&&b.k==='Instant'?"
    "this.compareTo(b):this.toEpochSecond()-b.toEpochSecond();return "
    "diff<0?-1:diff>0?1:this.n<b.n?-1:this.n>b.n?1:0;} "
    "compareTo(b:$Calendar):number{if(this.k==='Instant'){const "
    "x=this.y-b.y||this.m-b.m||this.d-b.d||this.s-b.s;return "
    "x<0?-1:x>0?1:this.n-b.n;}if(this.k==='ZoneOffset')return "
    "b.z-this.z;if(this.k==='OffsetTime'||this.k==='OffsetDateTime')"
    "{const order=this.compareInstant(b);if(order!==0)return order;}return "
    "this.y-b.y||this.m-b.m||this.d-b.d||(this.s<b.s?-1:this.s>b.s?1:this.n<b.n?-1:"
    "this.n>b.n?1:0);} "
    "isEqual(b:$Calendar):boolean{return "
    "this.compareInstant(b)===0;}isBefore(b:$Calendar):boolean{return "
    "this.compareInstant(b)<0;}isAfter(b:$Calendar):boolean{return "
    "this.compareInstant(b)>0;} "
    "equals(b:any):boolean{return "
    "b!=null&&this.k===b.k&&this.z===b.z&&this.compareTo(b)===0;} "
    "toString():string{ "
    "if(this.k==='Year')return String(this.y); "
    "const ym=$isoYear(this.y)+'-'+$pad(this.m,2);if(this.k==='YearMonth')return ym; "
    "const "
    "d=(this.k==='MonthDay'?'--'+$pad(this.m,2):ym)+'-'+$pad(this.d,2);if(this.k==='"
    "LocalDate'||this.k==='MonthDay')return d; "
    "const z=this.z<0?-this.z:this.z;const "
    "zone=z===0?'Z':(this.z<0?'-':'+')+$pad((z/3600)|0,2)+':'+$pad(((z/"
    "60)|0)%60,2)+(z%60===0?'':':'+$pad(z%60,2)); "
    "if(this.k==='ZoneOffset')return zone; "
    "let "
    "t=$pad(this.getHour(),2)+':'+$pad(this.getMinute(),2);if(this.k==='Instant'||this."
    "getSecond()!==0||"
    "this.n!==0)t+=':'+$pad(this.getSecond(),2); "
    "t+=$fraction(this.n); "
    "return "
    "(this.k==='LocalTime'||this.k==='OffsetTime'?'':d+'T')+t+(this.k==='OffsetTime'||"
    "this.k==='OffsetDateTime'||this.k==='Instant'?zone:'');} "
    "} ";

static const char calendar_parsing[] =
    "const $dateMIN=new $Calendar('LocalDate',-999999999,1,1,0,0,0); "
    "const $dateMAX=new $Calendar('LocalDate',999999999,12,31,0,0,0); "
    "const $dateEPOCH=new $Calendar('LocalDate',1970,1,1,0,0,0); "
    "function $dateDigits(t:string):number{if(t.length===0)throw new "
    "Error('DateTimeParseException'); "
    "for(let i=0;i<t.length;i++){let c=t.charCodeAt(i);if(c<48||c>57)throw new "
    "Error('DateTimeParseException');}return Number(t);} "
    "function $dateParse(k:string,t:string):$Calendar{ "
    "let "
    "md=k==='MonthDay',year=k==='Year',neg=t.startsWith('-'),pos=t.startsWith('+'); "
    "let i=neg||pos?1:0,end=year?t.length:t.indexOf('-',i),y=2000,m=1,d=1; "
    "if(md){if(!t.startsWith('--'))throw new Error('DateTimeParseException');end=1;} "
    "else{let "
    "width=end-i;if(width<1||width>10||(!year&&(width<4||width>9||(!neg&&pos!==(width>"
    "4)))))throw new Error('DateTimeParseException'); "
    "y=$dateDigits(t.substring(i,end))*(neg?-1:1);if(!year&&neg&&y===0)throw new "
    "Error('DateTimeParseException');} "
    "if(!year){if(t.length!==end+(k==='YearMonth'?3:6))throw new "
    "Error('DateTimeParseException');m=$dateDigits(t.substring(end+1,end+3)); "
    "if(k!=='YearMonth'){if(t.charAt(end+3)!=='-')throw new "
    "Error('DateTimeParseException');d=$dateDigits(t.substring(end+4));}} "
    "if(y< -999999999||y>999999999||m<1||m>12||d<1||d>$monthLength(y,m))throw new "
    "Error('DateTimeParseException'); "
    "return new $Calendar(k,y,m,d,0,0,0);} "
    "function $zone(seconds:number):$Calendar{return new "
    "$Calendar('ZoneOffset',2000,1,1,0,0,seconds);} "
    "function $offsetParts(h:number,m:number,s:number):$Calendar{ "
    "if(Math.abs(m)>59||Math.abs(s)>59||h*m<0||h*s<0||m*s<0)throw new "
    "Error('DateTimeException');return $zone(h*3600+m*60+s);} "
    "function $readOffset(t:string):$Calendar{ "
    "if(t==='Z')return $zone(0);let sign=t.charAt(0);if(sign!=='+'&&sign!=='-')throw "
    "new Error('DateTimeException'); "
    "let digits=t.substring(1);if(digits.length===1)digits='0'+digits; "
    "if(digits.length===5||digits.length===8){if(digits.charAt(2)!==':'||(digits."
    "length===8&&digits.charAt(5)!==':'))throw new Error('DateTimeException'); "
    "digits=digits.substring(0,2)+digits.substring(3,5)+digits.substring(6);} "
    "if(digits.length!==2&&digits.length!==4&&digits.length!==6)throw new "
    "Error('DateTimeException'); "
    "let factor=sign==='-'?-1:1;return "
    "$offsetParts(factor*$dateDigits(digits.substring(0,2)),digits.length>2?factor*$"
    "dateDigits(digits.substring(2,4)):0,digits.length>4?factor*$dateDigits(digits."
    "substring(4)):0);} ";

static const char calendar_instant[] =
    "function $instantHash(sec:number,n:number):number{return "
    "((sec^Math.floor(sec/4294967296))+51*n)|0;} "
    "function $instantMillis(ms:number):$Calendar{return "
    "$instant((ms-ms%1000)/1000,ms%1000*1000000);} "
    "function $instant(seconds:number,nanos?:number):$Calendar{ "
    "if(nanos===undefined)nanos=0; "
    "const carry=Math.floor(nanos/1000000000),epoch=seconds+carry;"
    "const days=Math.floor(epoch/86400),s=epoch-days*86400,n=nanos-carry*1000000000;";

static const char calendar_instant_civil[] =
    "return new $Calendar('Instant',1970,1,1,s,n,0).plusDays(days);} ";

/* Without other temporal types an Instant needs only a normalized UTC day,
 * second of day and nanosecond. Decode the Gregorian date only for text.
 * Keeping days separate also preserves small adjustments far from 1970. */
static const char epoch_fields[] =
    "class $Calendar{day:number;s:number;n:number;"
    "constructor(day:number,s:number,n:number){"
    "if(day< -365243219528||day>365241780837)throw new Error('DateTimeException');"
    "this.day=day;this.s=s;this.n=n;}"
    "get nano():number{return this.n;}getNano():number{return this.n;}"
    "toEpochSecond():number{return this.day*86400+this.s;}"
    "hashCode():number{return $instantHash(this.toEpochSecond(),this.n);}"
    "plusSeconds(v:number):$Calendar{const total=this.s+v,days=Math.floor(total/86400);"
    "return new $Calendar(this.day+days,total-days*86400,this.n);}"
    "plusNanos(v:number):$Calendar{const "
    "total=this.n+v,carry=Math.floor(total/1000000000);"
    "const s=this.s+carry,days=Math.floor(s/86400);"
    "return new $Calendar(this.day+days,s-days*86400,total-carry*1000000000);}"
    "minusSeconds(v:number):$Calendar{return this.plusSeconds(-v);}"
    "minusNanos(v:number):$Calendar{return this.plusNanos(-v);}"
    "compareTo(b:$Calendar):number{const diff=this.day-b.day||this.s-b.s;"
    "return diff<0?-1:diff>0?1:this.n-b.n;}"
    "isBefore(b:$Calendar):boolean{return this.compareTo(b)<0;}"
    "isAfter(b:$Calendar):boolean{return this.compareTo(b)>0;}"
    "equals(b:any):boolean{return b instanceof $Calendar&&this.compareTo(b)===0;}"
    "toString():string{const date=$civil(this.day),md=((date%10000)+10000)%10000;"
    "return $isoYear((date-md)/10000)+'-'+$pad((md/100)|0,2)+'-'+$pad(md%100,2)+'T'+"
    "$pad((this.s/3600)|0,2)+':'+$pad(((this.s/60)|0)%60,2)+':'+$pad(this.s%60,2)+"
    "$fraction(this.n)+'Z';}";

static const char calendar_factories[] =
    "function $calendarLimit(k:string,key:string):$Calendar{ "
    "if(k==='Instant'){if(key==='EPOCH')return $instant(0,0);return key==='MIN'?new "
    "$Calendar(k,-1000000000,1,1,0,0,0):new "
    "$Calendar(k,1000000000,12,31,86399,999999999,0);}let "
    "max=key==='MAX',date=k==='LocalDateTime'||k==='OffsetDateTime'; "
    "if(k==='ZoneOffset')return $zone(max?64800:key==='MIN'?-64800:0); "
    "let z=k==='OffsetTime'||k==='OffsetDateTime'?(max?-64800:64800):0; "
    "let d=max?$dateMAX:$dateMIN; "
    "return new "
    "$Calendar(k,date?d.y:2000,date?d.m:1,date?d.d:1,max?86399:key==='NOON'?43200:0,"
    "max?999999999:0,z);} "
    "function $clockParse(k:string,text:string):$Calendar{ "
    "let "
    "t=text.toUpperCase(),date=k==='LocalDateTime'||k==='OffsetDateTime',offset=k==='"
    "OffsetTime'||k==='OffsetDateTime'; "
    "let d=$dateEPOCH,z=0;if(date){let p=t.indexOf('T');if(p<0)throw new "
    "Error('DateTimeParseException');d=$dateParse('LocalDate',t.substring(0,p));t=t."
    "substring(p+1);} "
    "if(offset){let "
    "pos=Math.max(t.indexOf('Z'),t.indexOf('+'),t.indexOf('-'));if(pos<0)throw new "
    "Error('DateTimeParseException'); "
    "let "
    "suffix=t.substring(pos);if(suffix!=='Z'&&suffix.length!==6&&suffix.length!==9&&!("
    "date&&suffix.length===3))throw new Error('DateTimeParseException'); "
    "z=$readOffset(suffix).z;t=t.substring(0,pos);} "
    "if(t.length<5||t.charAt(2)!==':'||(t.length>5&&(t.length<8||t.charAt(5)!==':'))||("
    "t.length>8&&(t.charAt(8)!=='.'||t.length>18)))throw new "
    "Error('DateTimeParseException'); "
    "let "
    "h=$dateDigits(t.substring(0,2)),m=$dateDigits(t.substring(3,5)),s=t.length>5?$"
    "dateDigits(t.substring(6,8)):0; "
    "if(h>23||m>59||s>59)throw new Error('DateTimeParseException');let "
    "n=$dateDigits((t.substring(9)+'000000000').substring(0,9)); "
    "return new $Calendar(k,date?d.y:2000,date?d.m:1,date?d.d:1,h*3600+m*60+s,n,z);} "
    "function $makeTime(k:string,a:any[]):$Calendar{const "
    "s=a.length>2?a[2]:0;if(a[1]<0||a[1]>59||s<0||s>59)throw new "
    "Error('DateTimeException');return new "
    "$Calendar(k,2000,1,1,a[0]*3600+a[1]*60+s,a.length>3?a[3]:0,a.length>4?a[4].z:0);} "
    "function $yearDay(y:number,d:number):$Calendar{return new "
    "$Calendar('LocalDate',y,1,1,0,0,0).withDayOfYear(d);} "
    "function $calendar(k:string,f:string,...a:any[]):$Calendar{ "
    "if(f==='now')return "
    "$now(k,a[0]);if(f==='from'&&a[0].k==='ZonedDateTime')a[0]=a[0].dt; "
    "if(k==='Instant'){ "
    "if(f==='ofEpochMilli')return $instantMillis(a[0]); "
    "if(f==='ofEpochSecond')return $instant(a[0],a[1]); "
    "if(f==='from'){if(a[0].k!=='Instant'&&a[0].k!=='OffsetDateTime')throw new "
    "Error('DateTimeException');return a[0].toInstant();} "
    "if(f==='parse'){let "
    "text=a[0].toUpperCase(),i=text.indexOf('T');if(i<0||text.charAt(i+6)!==':')throw "
    "new Error('DateTimeParseException'); "
    "let "
    "leap=text.substring(i+1,i+9)==='23:59:60',end=text.substring(i+1,i+9)==='24:00:00'"
    "; "
    "if(leap||end)text=text.substring(0,i+1)+(leap?'23:59:59':'00:00:00')+text."
    "substring(i+9); "
    "let "
    "value=$clockParse('OffsetDateTime',text).toInstant();if(end&&value.n!==0)throw "
    "new Error('DateTimeParseException');return end?value.plusDays(1):value;}} "
    "if(f==='ofInstant'){if(a[1].k!=='ZoneOffset'&&a[1].k!=='ZoneId')throw new "
    "Error('DateTimeException');return a[0].atOffset(a[1]).asType(k);} "
    "if(f==='parse'){if(a.length===2)return "
    "a[1].parse(a[0]).asType(k);if(a.length!==1)throw new "
    "Error('UnsupportedOperationException');return "
    "k.endsWith('Time')?$clockParse(k,a[0]):$dateParse(k,a[0]);} "
    "if(k==='ZoneOffset'){ "
    "if(f==='from'){if(a[0].k!=='OffsetDateTime'&&a[0].k!=='OffsetTime'&&a[0].k!=='"
    "ZoneOffset')throw new Error('DateTimeException');return a[0].getOffset();} "
    "if(f==='of')return $readOffset(a[0]);if(f==='ofTotalSeconds')return "
    "$zone(a[0]);return $offsetParts(a[0],a.length>1?a[1]:0,a.length>2?a[2]:0);} "
    "if(f==='from')return a[0].asType(k); "
    "if(f==='ofEpochSecond'){let "
    "seconds=a[0]+a[2].z,days=Math.floor(seconds/"
    "86400),d=$dateEPOCH.plusDays(days);return new "
    "$Calendar(k,d.y,d.m,d.d,seconds-days*86400,a[1],0);} "
    "if(f==='of'&&a.length===2&&(k==='OffsetTime'||k==='OffsetDateTime'))return "
    "a[0].atOffset(a[1]); "

    "if(f==='of'){if(k==='MonthDay')a[0]=$monthNumber(a[0]);else "
    "if(k==='YearMonth'||k==='LocalDate'||(k==='LocalDateTime'&&a.length>3))a[1]=$"
    "monthNumber(a[1]);} "

    "if(f==='ofYearDay')return $yearDay(a[0],a[1]); "
    "if(f==='ofEpochDay')return new $Calendar(k,1970,1,1,0,0,0).plusDays(a[0]); "
    "if(f==='ofSecondOfDay')return new $Calendar(k,2000,1,1,a[0],0,0); "
    "if(f==='ofNanoOfDay')return new "
    "$Calendar(k,2000,1,1,(a[0]-a[0]%1000000000)/1000000000,a[0]%1000000000,0); "
    "if(k==='Year')return new $Calendar(k,a[0],1,1,0,0,0); "
    "if(k==='YearMonth')return new $Calendar(k,a[0],a[1],1,0,0,0); "
    "if(k==='MonthDay')return new $Calendar(k,2000,a[0],a[1],0,0,0); "
    "if(k==='LocalTime'||k==='OffsetTime')return $makeTime(k,a); "
    "if(k==='LocalDate')return new $Calendar(k,a[0],a[1],a[2],0,0,0); "
    "if(a.length<=3){const dt=a[1].atDate(a[0]);return "
    "a.length===3?dt.atOffset(a[2]):dt;} "
    "const t=$makeTime(k,a.slice(3));return new "
    "$Calendar(k,a[0],a[1],a[2],t.s,t.n,t.z); "
    "} ";

/* Instant methods taking temporal objects can be called through a parameter
 * even if the file never constructs a unit, zone, adjuster or field. Check
 * all selectors conservatively, including callers with erased receiver types. */
static int epoch_only(Java *j) {
  if (j->calendar != JAVA_EPOCH_INSTANT || j->sdk_enums || j->amounts) {
    return 0;
  }
  static const char *const extended[] = {
      "adjustInto",  "atOffset", "atZone", "get",   "getLong",
      "isSupported", "minus",    "plus",   "query", "range",
      "truncatedTo", "until",    "with"};
  Lexer scan = {.source = j->l.source, .java_literals = 1};
  lex_next(&scan);
  while (scan.token.kind != TOK_END) {
    if (token_take(&scan, ".") || token_take(&scan, ":")) {
      for (size_t i = 0; i < sizeof extended / sizeof *extended; ++i) {
        if (token_is(&scan, extended[i])) {
          return 0;
        }
      }
    } else {
      lex_next(&scan);
    }
  }
  return 1;
}

/* Reuse the enum objects emitted for explicit enum references so identity
 * comparisons also work for date fields and TemporalAmount.getUnits(). */
static inline const char *calendar_source(Java *j) {
  if (epoch_only(j)) {
    return format(j, "%s%s%s}%sreturn new $Calendar(days,s,n);}", calendar_text,
                  epoch_fields, calendar_epoch, calendar_instant);
  }
  const char *calendar = format(
      j, "%s%s%s%s%s%s%s%s%s%s%s%s%s", calendar_text, calendar_fields, calendar_epoch,
      calendar_zones, calendar_hash, calendar_dates, calendar_arithmetic,
      calendar_temporal, calendar_comparison, calendar_parsing, calendar_instant,
      calendar_instant_civil, calendar_factories);
  const char *months = sdk_enum_member(j, "java.time.Month", "values");
  const char *days = sdk_enum_member(j, "java.time.DayOfWeek", "values");
  const char *units = sdk_enum_member(j, "java.time.temporal.ChronoUnit", "valueOf");
  const char *iso = sdk_enum_member(j, "java.time.chrono.IsoEra", "values");
  const char *roc = sdk_enum_member(j, "java.time.chrono.MinguoEra", "values");
  const char *thai = sdk_enum_member(j, "java.time.chrono.ThaiBuddhistEra", "values");
  const char *fields = sdk_enum_member(j, "java.time.temporal.ChronoField", "valueOf");
  const char *hijrah = sdk_enum_member(j, "java.time.chrono.HijrahEra", "values");
  const char *styles = sdk_enum_member(j, "java.time.format.TextStyle", "values");
  const char *resolver =
      (j->calendar & 32)
          ? sdk_enum_member(j, "java.time.format.ResolverStyle", "valueOf")
          : NULL;
  return format(
      j,
      "function $textStyles():any[]{return %s();} %s "
      "function $months():any[]{return %s();} function $weekdays():any[]{return %s();} "
      "function $chronoUnit(n:string):any{return %s(n);} "
      "function $eraValues(s:number):any[]{return s===0?%s():s<0?%s():%s();} "
      "function $chronoField(n:string):any{return %s(n);} function "
      "$hijrahEras():any[]{return %s();} %s %s %s %s %s %s %s %s %s %s %s",
      styles,
      resolver ? format(j, "function $resolveStyle(n:string):any{return %s(n);} %s",
                        resolver, time_format_support)
               : "",
      months, days, units, iso, roc, thai, fields, hijrah, time_field_support,
      chronology_support, calendar, zoned_support, japanese_support,
      (j->calendar & 64) ? hijrah_support : "",
      (j->calendar & 2) ? "function $currentZone():any{if($userZone!=null)return "
                          "$userZone.toZoneId();return $systemOffset();}"
                        : "function $currentZone():any{return $systemOffset();}",
      j->amounts ? "" : amount_support, (j->calendar & 2) ? util_time_support : "",
      (j->calendar & 4) ? date_format_support : "",
      (j->calendar & 8) ? message_format_support : "");
}
