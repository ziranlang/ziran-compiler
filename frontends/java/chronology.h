/* These calendars share ISO month boundaries and epoch days. Translate years
 * only at the API boundary so leap tests and arithmetic stay Gregorian. */
static const char *chronology_call(Java *j) {
  const char *types[] = {"IsoChronology", "MinguoChronology", "ThaiBuddhistChronology",
                         "MinguoDate",    "ThaiBuddhistDate", "Chronology"};
  const char *objects[] = {"$isoChronology", "$roc", "$thai", "$roc", "$thai"};
  for (int i = 0; i < 6; i++) {
    Lexer look;
    const char *owner = format(j, "java.time.chrono.%s", types[i]);
    const char *name = sdk_member(j, owner, &look);
    if (!name) {
      continue;
    }
    if (i < 3 ? strcmp(name, "INSTANCE")
              : (!token_is(&look, "(") || (strcmp(name, "of") && strcmp(name, "from") &&
                                           (i == 5 || strcmp(name, "now"))))) {
      continue;
    }
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    j->calendar |= 1;
    if (i == 5 && !strcmp(name, "of")) {
      j->calendar |= 64;
    }
    if (i < 3) {
      write_word(j, objects[i]);
    } else {
      write_word(
          j, i == 5 ? (!strcmp(name, "of") ? "$lookupChronology" : "$chronologyFrom")
                    : format(j, "%s.%s", objects[i],
                             !strcmp(name, "now") ? "dateNow" : "date"));
      argument_list(j, NULL);
    }
    return owner;
  }
  return NULL;
}

static const char chronology_support[] =
    "class $EraList{a:any[];constructor(a:any[]){this.a=a;}size():number{return "
    "this.a.length;}"
    "get(i:number):any{if(i<0||i>=this.a.length)throw new "
    "Error('IndexOutOfBoundsException');return this.a[i];}"
    "contains(e:any):boolean{return this.a.indexOf(e)>=0;}} "
    "class $Chronology{id:string;type:string;shift:number;"
    "getDisplayName(s:any,l:any):string{if(l.getLanguage()!=='en')throw new "
    "Error('Unsupported chronology locale');return "
    "this.id==='ISO'?'ISO':this.id==='Minguo'?'Minguo "
    "Calendar':this.id==='ThaiBuddhist'?'Buddhist "
    "Calendar':this.id==='Japanese'?'Japanese Calendar':this.id;} "
    "constructor(id:string,type:string,shift:number){this.id=id;this.type=type;this."
    "shift=shift;}"
    "getId():string{return this.id;}getCalendarType():string{return "
    "this.type;}toString():string{return this.id;}"
    "range(f:any):any{return $chronoRange(this,f);} "
    "compareTo(c:any):number{let n=Math.min(this.id.length,c.id.length);for(let "
    "i=0;i<n;i++){let d=this.id.charCodeAt(i)-c.id.charCodeAt(i);if(d!==0)return "
    "d;}return this.id.length-c.id.length;} "
    "period(y:number,m:number,d:number):any{let p=new $Period(y,m,d);return "
    "this.shift===0?p:new $EraPeriod(this,p);} "
    "equals(o:any):boolean{return o===this;}isIsoBased():boolean{return true;}"
    "isLeapYear(y:number):boolean{return $isLeap(y-this.shift);}"
    "eraOf(v:number):any{if(v!==0&&v!==1)throw new Error('DateTimeException');return "
    "$eraValues(this.shift)[v];}"
    "eras():$EraList{return new $EraList($eraValues(this.shift));}"
    "prolepticYear(e:any,y:number):number{if(e===this.eraOf(1))return "
    "y;if(e===this.eraOf(0))return 1-y;throw new Error('ClassCastException');}"
    "wrap(d:$Calendar):any{return this.shift===0?d:new $EraDate(this,d);}"
    "dateEpochDay(v:number):any{return this.wrap($dateEPOCH.plusDays(v));}"
    "dateYearDay(...a:any[]):any{let "
    "y=a.length===3?this.prolepticYear(a[0],a[1]):a[0];return "
    "this.wrap($yearDay(y-this.shift,a[a.length-1]));}"
    "date(...a:any[]):any{if(a.length===1){let "
    "t=a[0];if(t.k==='ZonedDateTime')t=t.dt;if(t.k!=='LocalDate'&&t.k!=='LocalDateTime'"
    "&&t.k!=='OffsetDateTime'&&t.k!=="
    "'EraDate')throw new Error('DateTimeException');return "
    "this.dateEpochDay(t.toEpochDay());}"
    "let y=a.length===4?this.prolepticYear(a[0],a[1]):a[0];return this.wrap(new "
    "$Calendar('LocalDate',y-this.shift,a[a.length-2],a[a.length-1],0,0,0));}"
    "epochSecond(...a:any[]):number{let "
    "i=a.length-6,y=i===2?this.prolepticYear(a[0],a[1]):a[0];"
    "let clock=$makeTime('LocalTime',[a[i+2],a[i+3],a[i+4]]);return "
    "this.date(y,a[i],a[i+1]).toEpochDay()*86400+clock.s-a[i+5].z;}"
    "dateNow(t?:any):any{return "
    "this.date($now('LocalDate',t));}zonedDateTime(t:any,z?:any):any{return "
    "z===undefined?$fromZoned(t,this):$zoned(t,z,this);} "
    "localDateTime(t:any):any{if(t.k==='ZonedDateTime')t=t.dt;if(t.k!=='LocalDateTime'&"
    "&t.k!=='OffsetDateTime'&&t.k!=='"
    "EraDateTime')throw new Error('DateTimeException');let "
    "d=t.asType('LocalDateTime');return this.shift===0?d:new $EraDateTime(this,d);}} "
    "const $isoChronology=new $Chronology('ISO','iso8601',0);const $roc=new "
    "$Chronology('Minguo','roc',-1911);const $thai=new "
    "$Chronology('ThaiBuddhist','buddhist',543); "
    "const $additionalChronologies:any[]=[]; "
    "function $lookupChronology(s:string):$Chronology{for(const c of "
    "[$isoChronology,$roc,$thai,$japanese,...$additionalChronologies]){if(c.id===s||c."
    "type===s)return c;}throw "
    "new "
    "Error('DateTimeException');} "
    "function $chronologyFrom(t:any):$Chronology{return "
    "t.k==='EraDate'||t.k==='EraDateTime'||t.k==='ZonedDateTime'?t.c:$isoChronology;} "
    "class "
    "$EraDate{k:string;c:$Chronology;iso:$Calendar;y:number;constructor(c:$Chronology,"
    "d:$Calendar){this.k='EraDate';this.c=c;this.iso=d;this.y=d.y+c.shift;}"
    "getChronology():$Chronology{return this.c;}getEra():any{return "
    "this.c.eraOf(this.y>0?1:0);}"
    "toEpochDay():number{return this.iso.toEpochDay();}lengthOfMonth():number{return "
    "this.iso.lengthOfMonth();}"
    "lengthOfYear():number{return this.iso.lengthOfYear();}isLeapYear():boolean{return "
    "this.iso.isLeapYear();}"
    "asType(k:string):$Calendar{if(k!=='LocalDate')throw new "
    "Error('DateTimeException');return this.iso;}"
    "equals(o:any):boolean{return o!=null&&this.c===o.c&&this.iso.equals(o.iso);}"
    "isSupported(f:any):boolean{return "
    "this.iso.isSupported(f);}range(f:any):any{return "
    "$refine(this,f);}query(q:any):any{return q.queryFrom(this);} "
    "get(f:any):number{return this.range(f).checkValidIntValue(this.getLong(f),f);} "
    "hashCode():number{let h=0;for(let "
    "i=0;i<this.c.id.length;i++)h=(h*31+this.c.id.charCodeAt(i))|0;return "
    "h^this.iso.hashCode();} "
    "getLong(f:any):number{let n=f.name();if(n==='YEAR')return "
    "this.y;if(n==='YEAR_OF_ERA')return this.y>0?this.y:1-this.y;"
    "if(n==='ERA')return this.y>0?1:0;if(n==='PROLEPTIC_MONTH')return "
    "this.y*12+this.iso.m-1;return this.iso.getLong(f);}"
    "with(f:any,v?:number):$EraDate{if(v===undefined)return f.adjustInto(this);let "
    "n=f.name();if(n==='YEAR_OF_ERA'){if(v<1)throw "
    "new Error('DateTimeException');v=this.y>0?v:1-v;}"
    "if(n==='ERA'){if(v!==0&&v!==1)throw new "
    "Error('DateTimeException');v=v===this.getLong(f)?this.y:1-this.y;}"
    "if(n==='YEAR'||n==='YEAR_OF_ERA'||n==='ERA')return new "
    "$EraDate(this.c,this.iso.withYear(v-this.c.shift));"
    "return new "
    "$EraDate(this.c,this.iso.with(f,n==='PROLEPTIC_MONTH'?v-this.c.shift*12:v));}"
    "plus(v:any,u?:any):$EraDate{if(u===undefined){if(!(v instanceof $EraPeriod))throw "
    "new Error('DateTimeException');return v.addTo(this);}return new "
    "$EraDate(this.c,this.iso.plus(v,u));} "
    "minus(v:any,u?:any):$EraDate{return "
    "u===undefined?this.plus(v.negated()):this.plus(-v,u);} "
    "atTime(t:$Calendar):$EraDateTime{return new "
    "$EraDateTime(this.c,this.iso.atTime(t));} "
    "until(b:any,u?:any):any{let d=b.asType('LocalDate');return u===undefined?new "
    "$EraPeriod(this.c,this.iso.until(d)):this.iso.until(d,u);} "
    "isBefore(b:any):boolean{return "
    "this.toEpochDay()<b.toEpochDay();}isAfter(b:any):boolean{return "
    "this.toEpochDay()>b.toEpochDay();}isEqual(b:any):boolean{return "
    "this.toEpochDay()===b.toEpochDay();} "
    "compareTo(b:any):number{let d=this.toEpochDay()-b.toEpochDay();return "
    "d<0?-1:d>0?1:this.c.compareTo(b.getChronology());} "
    "adjustInto(t:any):any{return "
    "t.with($chronoField('EPOCH_DAY'),this.toEpochDay());} "
    "toString():string{return this.c.id+' '+this.getEra().name()+' "
    "'+(this.y>0?this.y:1-this.y)+'-'+$pad(this.iso.m,2)+'-'+$pad(this.iso.d,2);}} "
    "class $EraPeriod{ "
    "c:$Chronology;p:$Period; "
    "constructor(c:$Chronology,p:$Period){this.c=c;this.p=p;} "
    "getChronology():$Chronology{return this.c;} "
    "getUnits():any{return this.p.getUnits();}get(u:any):number{return this.p.get(u);} "
    "isNegative():boolean{return this.p.isNegative();}isZero():boolean{return "
    "this.p.isZero();} "
    "check(other:any):void{if(other.c!==this.c)throw new Error('DateTimeException');} "
    "plus(other:any):$EraPeriod{this.check(other);return new "
    "$EraPeriod(this.c,this.p.plus(other.p));} "
    "minus(other:any):$EraPeriod{this.check(other);return new "
    "$EraPeriod(this.c,this.p.minus(other.p));} "
    "normalized():$EraPeriod{return new $EraPeriod(this.c,this.p.normalized());} "
    "multipliedBy(v:number):$EraPeriod{return new "
    "$EraPeriod(this.c,this.p.multipliedBy(v));} "
    "negated():$EraPeriod{return this.multipliedBy(-1);} "
    "addTo(t:any):any{this.check(t);return this.c.wrap(this.p.addTo(t.iso));} "
    "subtractFrom(t:any):any{this.check(t);return "
    "this.c.wrap(this.p.subtractFrom(t.iso));} "
    "equals(b:any):boolean{return b instanceof "
    "$EraPeriod&&this.c===b.c&&this.p.equals(b.p);} "
    "toString():string{return this.c.id+' '+this.p.toString();}} "
    "class $EraDateTime{ "
    "k:string;c:$Chronology;iso:$Calendar; "
    "constructor(c:$Chronology,iso:$Calendar){this.k='EraDateTime';this.c=c;this.iso="
    "iso;} "
    "getChronology():$Chronology{return this.c;} "
    "toLocalDate():any{return "
    "this.c.wrap(this.iso.toLocalDate());}toLocalTime():$Calendar{return "
    "this.iso.toLocalTime();} "
    "atZone(z:any):any{return "
    "$zoned(this.iso,z,this.c);}toEpochSecond(z:$Calendar):number{return "
    "this.iso.toEpochSecond(z);}toInstant(z:$Calendar):$Calendar{return "
    "this.iso.toInstant(z);} "
    "toEpochDay():number{return "
    "this.iso.toEpochDay();}asType(k:string):$Calendar{return this.iso.asType(k);} "
    "isSupported(f:any):boolean{return "
    "this.iso.isSupported(f);}range(f:any):any{return "
    "f.isDateBased()?this.toLocalDate().range(f):this.iso.range(f);} "
    "getLong(f:any):number{return "
    "f.isDateBased()?this.toLocalDate().getLong(f):this.iso.getLong(f);} "
    "get(f:any):number{return this.range(f).checkValidIntValue(this.getLong(f),f);} "
    "query(q:any):any{return q.queryFrom(this);} "
    "toString():string{return "
    "this.toLocalDate().toString()+'T'+this.toLocalTime().toString();}} ";
