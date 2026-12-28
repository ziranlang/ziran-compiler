/* Mutable java.util dates share java.time epoch arithmetic. Emit this adapter
 * only for java.util consumers, including nested factories and constructors. */
static const char *util_time_call(Java *j) {
  Lexer look = j->l;
  const char *target = NULL, *owner = NULL;
  if (token_take(&look, "new")) {
    if (look.token.kind != TOK_NAME) {
      return NULL;
    }
    Name *import = lookup(j->declared_types, look.token.text);
    if (import && !import->type) {
      return NULL;
    }
    owner = import ? import->type : look.token.text;
    if (!import && strcmp(owner, "java")) {
      return NULL;
    }
    lex_next(&look);
    while (token_take(&look, ".") && look.token.kind == TOK_NAME) {
      owner = format(j, "%s.%s", owner, look.token.text);
      lex_next(&look);
    }
    if (!token_is(&look, "(")) {
      return NULL;
    }
    if (!strcmp(owner, "java.sql.Date") || !strcmp(owner, "java.sql.Time") ||
        !strcmp(owner, "java.sql.Timestamp")) {
      target = "$sqlTemporal";
    }
    if (!strcmp(owner, "java.util.Date")) {
      target = "new $UtilDate";
    }
    if (!strcmp(owner, "java.util.GregorianCalendar")) {
      target = "new $Gregorian";
    }
    if (!strcmp(owner, "java.util.SimpleTimeZone")) {
      target = "new $SimpleZone";
    }
    if (!strcmp(owner, "java.util.Calendar.Builder")) {
      target = "new $CalendarBuilder";
    }
  } else {
    static const struct {
      const char *owner, *method, *target;
    } methods[] = {{"java.util.Calendar", "getInstance", "$gregorian"},
                   {"java.sql.Date", "valueOf", "$sqlTemporal"},
                   {"java.sql.Time", "valueOf", "$sqlTemporal"},
                   {"java.sql.Timestamp", "valueOf", "$sqlTemporal"},
                   {"java.sql.Timestamp", "from", "$sqlTemporal"},
                   {"java.util.Date", "from", "$dateFrom"},
                   {"java.util.Date", "UTC", "$dateUTC"},
                   {"java.util.TimeZone", "getTimeZone", "$utilZone"},
                   {"java.util.TimeZone", "getDefault", "$defaultZone"},
                   {"java.util.TimeZone", "setDefault", "$setDefaultZone"}};

    for (size_t i = 0; i < sizeof methods / sizeof methods[0]; i++) {
      const char *name = sdk_call(j, methods[i].owner, &look);
      if (name && !strcmp(name, methods[i].method)) {
        owner = methods[i].owner;
        target = methods[i].target;
        break;
      }
    }
  }
  if (!target) {
    return NULL;
  }
  while (j->l.token.start < look.token.start) {
    next(j);
  }
  j->calendar |= 2;
  write_word(j, target);
  if (!strcmp(target, "$sqlTemporal")) {
    j->calendar |= 16;
    argument_list(j, format(j, "'%s'", owner + 9));
  } else {
    arguments(j);
  }
  return owner;
}

static const char util_time_support[] =
    "function $modulo(v:number,n:number):number{return v-Math.floor(v/n)*n;} "
    "function $weekday(day:number):number{return $modulo(day+4,7)+1;} "
    "function "
    "$wall(y:number,m:number,d:number,h:number,min:number,s:number,ms:number):number{ "
    "return "
    "($epoch(y+Math.floor(m/"
    "12),$modulo(m,12)+1,1)+d-1)*86400000+h*3600000+min*60000+s*1000+ms;} "
    "function $millisInstant(t:number):$Calendar{let s=Math.floor(t/1000);return "
    "$instant(s,(t-s*1000)*1000000);} "
    "function $hostOffset(t:number):number{let "
    "p:any=localTime(Math.floor(t/1000));return -p.offset*60000;} "
    "function $zoneID(offset:number):string{let "
    "n=Math.floor(Math.abs(offset)/60000);return "
    "'GMT'+(offset<0?'-':'+')+$pad(Math.floor(n/60),2)+':'+$pad(n%60,2);} "
    "class $SimpleZone{ "
    "raw:number;id:string;start:number[];end:number[];year:number;saving:number;host:"
    "boolean;fixed:boolean; "
    "constructor(raw:number,id:string,...rules:number[]){this.raw=raw;this.id=id;this."
    "year=0;this.start=[];this.end=[];this.host=false;this.fixed=false;this.saving="
    "3600000; "
    "if(rules.length){if(rules.length!==8&&rules.length!==9&&rules.length!==11)throw "
    "new Error('IllegalArgumentException');let "
    "n=rules.length===11?5:4;this.start=this.valid(rules.slice(0,n));this.end=this."
    "valid(rules.slice(n,n*2));if(rules.length>n*2)this.setDSTSavings(rules[n*2]);}} "
    "clone():$SimpleZone{let z=new "
    "$SimpleZone(this.raw,this.id);z.start=this.start.slice();z.end=this.end.slice();z."
    "year=this.year;z.saving=this.saving;z.host=this.host;z.fixed=this.fixed;return "
    "z;} "
    "toZoneId():any{return $parseZone(this.id);}getID():string{return "
    "this.id;}setID(s:string):void{this.id=s;} "
    "getRawOffset():number{return "
    "this.raw;}setRawOffset(v:number):void{this.raw=v;this.host=false;} "
    "setStartYear(y:number):void{this.year=y;} "
    "setDSTSavings(v:number):void{if(v<=0)throw new "
    "Error('IllegalArgumentException');this.saving=v;} "
    "getDSTSavings():number{return this.useDaylightTime()?this.saving:0;} "
    "valid(r:number[]):number[]{let "
    "m=r[0],d=r[1],w=r[2];if(d!==0&&(m<0||m>11||Math.abs(w)>7||r[3]<0||r[3]>86400000||"
    "Math.abs(d)>(w>0?5:$monthLength(2001,m+1))||w===0&&d<0))throw new "
    "Error('IllegalArgumentException');return r;} "
    "rule(a:any[]):number[]{if(a.length===3)return "
    "[a[0],a[1],0,a[2]];if(a.length===5)return "
    "[a[0],a[4]?a[1]:-a[1],-a[2],a[3]];return [a[0],a[1],a[2],a[3]];} "
    "setStartRule(...a:any[]):void{this.start=this.valid(this.rule(a));}setEndRule(..."
    "a:any[]):void{this.end=this.valid(this.rule(a));} "
    "useDaylightTime():boolean{if(this.host){let y=$millisInstant(Date.now()).y;return "
    "$hostOffset($epoch(y,1,1)*86400000)!==$hostOffset($epoch(y,7,1)*86400000);}return "
    "this.start.length>0&&this.end.length>0&&this.start[1]!==0&&this.end[1]!==0;} "
    "observesDaylightTime():boolean{return this.useDaylightTime();} "
    "transition(y:number,r:number[],end:boolean):number{ "
    "let "
    "first=$epoch(y,r[0]+1,1),d=r[1],w=r[2],mode=r.length===5?r[4]:0,day=first+Math."
    "abs(d)-1; "
    "if(w>0){if(d>0)day=first+$modulo(w-$weekday(first),7)+7*(d-1);else{let "
    "last=first+$monthLength(y,r[0]+1)-1;day=last-$modulo($weekday(last)-w,7)+7*(d+1);}"
    "} "
    "if(w<0)day+=d>0?$modulo(-w-$weekday(day),7):-$modulo($weekday(day)+w,7); "
    "return day*86400000+r[3]-(mode===2?0:this.raw)-(end&&mode===0?this.saving:0);} "
    "getOffset(...a:number[]):number{let "
    "t=a.length===1?a[0]:$wall(a[0]===0?1-a[1]:a[1],a[2],a[3],0,0,0,a[5])-this.raw; "
    "if(this.host)return $hostOffset(t);if(!this.useDaylightTime())return this.raw; "
    "let y=$millisInstant(t+this.raw).y;if(y<this.year)return this.raw; "
    "let "
    "start=this.transition(y,this.start,false),end=this.transition(y,this.end,true); "
    "return this.raw+((start<end?t>=start&&t<end:t>=start||t<end)?this.saving:0);} "
    "inDaylightTime(d:any):boolean{return this.getOffset(d.getTime())!==this.raw;} "
    "resolve(w:number):number{let t=w-this.raw;let dst=this.getDSTSavings();return "
    "dst&&this.getOffset(t)!==this.raw&&this.getOffset(t-dst)!==this.raw?t-dst:t;} "
    "hasSameRules(z:any):boolean{return "
    "z!=null&&this.raw===z.raw&&this.host===z.host&&this.useDaylightTime()===z."
    "useDaylightTime()&&(!this.useDaylightTime()||this.year===z.year&&this.saving===z."
    "saving&&this.start.join(',')===z.start.join(',')&&this.end.join(',')===z.end.join("
    "','));} "
    "hashCode():number{if(this.fixed)return this.raw;"
    "if($androidLibcore){let hash=this.raw;for(let rule of [this.start,this.end]){"
    "if(rule.length)hash^=rule[0]^(rule[2]<0?Math.abs(rule[1]):rule[1])^Math.abs(rule["
    "2])^rule[3];}return hash;}"
    "let h=0;for(let "
    "i=0;i<this.id.length;i++)h=(31*h+this.id.charCodeAt(i))|0; "
    "h=(31*h+this.raw)|0;let dst=this.useDaylightTime();h=(31*h+(dst?1231:1237))|0; "
    "if(dst&&!this.host){for(let r of [this.start,this.end]){for(let j=0;j<4;j++){let "
    "v=r[j];if(j===2||j===1&&r[2]<0)v=Math.abs(v);h=(31*h+v)|0;}}}return h;} "
    "equals(z:any):boolean{return z!=null&&z.id===this.id&&this.hasSameRules(z);}} "
    "function $utilZone(id:any):$SimpleZone{let z=$fixedZone(id);z.fixed=true;return "
    "z;} "
    "function $fixedZone(id:any):$SimpleZone{ "
    "if(id instanceof $FixedId)id=id.getId();if(typeof id!=='string'){let "
    "z=id.getTotalSeconds()*1000;return new "
    "$SimpleZone(z,z===0?'UTC':$zoneID(z));} "
    "if(id==='GMT'||id==='UTC'||id==='Etc/UTC'||id==='Etc/GMT')return new "
    "$SimpleZone(0,id); "
    "if(!id.startsWith('GMT+')&&!id.startsWith('GMT-'))throw new Error('Unsupported "
    "time zone: '+id); "
    "let digits=id.substring(4),p=digits.indexOf(':'),h=0,m=0; "
    "if(p>=0){if(p>2||digits.length!==p+3)throw new "
    "Error('IllegalArgumentException');h=$dateDigits(digits.substring(0,p));m=$"
    "dateDigits(digits.substring(p+1));} "
    "else{let "
    "n=$dateDigits(digits);if(digits.length>2){h=Math.floor(n/100);m=n%100;}else h=n;} "
    "if(h>23||m>59)throw new Error('IllegalArgumentException');let "
    "v=(id.charAt(3)==='-'?-1:1)*(h*60+m)*60000; "
    "return new $SimpleZone(v,v===0?id.substring(0,4)+'00:00':$zoneID(v));} "
    "let $userZone:any=null; "
    "function $defaultZone():$SimpleZone{if($userZone!=null)return "
    "$userZone.clone();let y=$millisInstant(Date.now()).y;let "
    "raw=Math.min($hostOffset($epoch(y,1,1)*86400000),$hostOffset($epoch(y,7,1)*"
    "86400000));let z=new $SimpleZone(raw,$zoneID(raw));z.host=true;return z;} "
    "function $setDefaultZone(z:any):void{$userZone=z==null?null:z.clone();} "
    "function "
    "$dateUTC(y:number,m:number,d:number,h:number,min:number,s:number):number{return "
    "$wall(y+1900,m,d,h,min,s,0);} "
    "function $dateFrom(i:$Calendar):$UtilDate{return new "
    "$UtilDate(i.toEpochMilli());} "
    "class $UtilDate{ "
    "t:number;constructor(...a:number[]){if(a.length===1&&typeof a[0]!=='number')throw "
    "new Error('Unsupported date "
    "input');this.t=a.length===0?Date.now():a.length===1?a[0]:$defaultZone().resolve($"
    "wall(a[0]+1900,a[1],a[2],a.length>3?a[3]:0,a.length>4?a[4]:0,a.length>5?a[5]:0,0))"
    ";} "
    "getTime():number{return "
    "this.t;}setTime(v:number):void{this.t=v;}clone():$UtilDate{return new "
    "$UtilDate(this.t);} "
    "compareTo(d:$UtilDate):number{return "
    "this.t<d.t?-1:this.t>d.t?1:0;}before(d:$UtilDate):boolean{return "
    "this.t<d.t;}after(d:$UtilDate):boolean{return this.t>d.t;} "
    "equals(d:any):boolean{return d!=null&&this.t===d.t;}hashCode():number{return "
    "this.t^Math.floor(this.t/4294967296);} "
    "toInstant():$Calendar{return $millisInstant(this.t);}local():$Calendar{return "
    "$millisInstant(this.t+$defaultZone().getOffset(this.t));} "
    "getTimezoneOffset():number{return -$defaultZone().getOffset(this.t)/60000;} "
    "getYear():number{return this.local().y-1900;}getMonth():number{return "
    "this.local().m-1;}getDate():number{return this.local().d;}getDay():number{return "
    "$weekday(this.local().toEpochDay())-1;} "
    "getHours():number{return this.local().getHour();}getMinutes():number{return "
    "this.local().getMinute();}getSeconds():number{return this.local().getSecond();} "
    "change(i:number,v:number):void{let "
    "d=this.local(),a=[d.y,d.m-1,d.d,d.getHour(),d.getMinute(),d.getSecond()];a[i]=v;"
    "this.t=$defaultZone().resolve($wall(a[0],a[1],a[2],a[3],a[4],a[5],d.n/1000000));} "
    "setYear(v:number):void{this.change(0,v+1900);}setMonth(v:number):void{this.change("
    "1,v);}setDate(v:number):void{this.change(2,v);}setHours(v:number):void{this."
    "change(3,v);}setMinutes(v:number):void{this.change(4,v);}setSeconds(v:number):"
    "void{this.change(5,v);} "
    "toString():string{let d=this.local(),z=$defaultZone();let "
    "weekday=['Sun','Mon','Tue','Wed','Thu','Fri','Sat'][this.getDay()];let "
    "month=['Jan','Feb','Mar','Apr','May','Jun','Jul','Aug','Sep','Oct','Nov','Dec'][d."
    "m-1];let id=z.id==='UTC'||z.id==='GMT'?z.id:$zoneID(z.getOffset(this.t));return "
    "weekday+' '+month+' '+$pad(d.d,2)+' "
    "'+$pad(d.getHour(),2)+':'+$pad(d.getMinute(),2)+':'+$pad(d.getSecond(),2)+' "
    "'+id+' '+d.y;} "
    "toGMTString():string{let d=this.toInstant();return d.d+' "
    "'+['Jan','Feb','Mar','Apr','May','Jun','Jul','Aug','Sep','Oct','Nov','Dec'][d.m-1]"
    "+' '+d.y+' "
    "'+$pad(d.getHour(),2)+':'+$pad(d.getMinute(),2)+':'+$pad(d.getSecond(),2)+' "
    "GMT';}} "
    "function $gregorian(...a:any[]):$Gregorian{return new $Gregorian(...a);} "
    "class $Gregorian{ "
    "z:$SimpleZone;t:number;first:number;minimal:number;lenient:boolean;change:number;"
    "mask:number;pending:number[];dirty:boolean; "
    "constructor(...a:any[]){this.z=a.length&&typeof "
    "a[0]!=='number'?a[0].clone():$defaultZone();this.first=1;this.minimal=1;this."
    "lenient=true;this.change=-12219292800000;this.pending=[];this.dirty=false;this."
    "mask=131071;this.t=Date.now();if(a.length>=3){this.clear();this.set(...a);}} "
    "clone():$Gregorian{let c=new "
    "$Gregorian(this.z);c.first=this.first;c.minimal=this.minimal;c.lenient=this."
    "lenient;c.change=this.change;c.t=this.t;c.mask=this.mask;c.dirty=this.dirty;c."
    "pending=this.pending.slice();return c;} "
    "getCalendarType():string{return 'gregory';}getTimeZone():$SimpleZone{return "
    "this.z;}setTimeZone(z:$SimpleZone):void{this.z=z;} "
    "getGregorianChange():$UtilDate{return new "
    "$UtilDate(this.change);}setGregorianChange(d:$UtilDate):void{this.change=d."
    "getTime();} "
    "isLeapYear(y:number):boolean{return "
    "$epoch(y,3,1)*86400000<this.change?y%4===0:$isLeap(y);} "
    "monthDays(y:number,m:number):number{return "
    "m===1&&this.isLeapYear(y)?29:$monthLength(y,m+1);} "
    "start(y:number,m:number,d:number):number{y+=Math.floor(m/12);m=$modulo(m,12);let "
    "g=$epoch(y,m+1,1)+d-1;if(g*86400000>=this.change)return g; "
    "let prior=y-(m<2?1:0);return g+Math.floor(prior/100)-Math.floor(prior/400)-2;} "
    "fields():number[]{let "
    "offset=this.z.getOffset(this.t),wall=this.t+offset,day=Math.floor(wall/"
    "86400000),d=$millisInstant(wall),y=d.y,m=d.m-1,dom=d.d; "
    "if(day*86400000<this.change){y=Math.floor((day+719164)/"
    "365.25);while(this.start(y,0,1)>day)y--;while(this.start(y+1,0,1)<=day)y++;m=0;"
    "while(m<11&&this.start(y,m+1,1)<=day)m++;dom=day-this.start(y,m,1)+1;} "
    "let h=d.getHour(),wy=this.weekYear(y,day);return "
    "[y>0?1:0,y>0?y:1-y,m,Math.floor((day-this.weekStart(wy,0))/"
    "7)+1,Math.floor((day-this.weekStart(y,m))/"
    "7)+1,dom,day-this.start(y,0,1)+1,$weekday(day),Math.floor((dom-1)/"
    "7)+1,Math.floor(h/12),h%12,h,d.getMinute(),d.getSecond(),d.n/"
    "1000000,this.z.raw,offset-this.z.raw];} "
    "weekStart(y:number,m:number):number{let "
    "day=this.start(y,m,1),back=$modulo($weekday(day)-this.first,7);return "
    "day-back+(7-back<this.minimal?7:0);} "
    "weekYear(y:number,day:number):number{return "
    "day<this.weekStart(y,0)?y-1:day>=this.weekStart(y+1,0)?y+1:y;} "
    "getWeekYear():number{this.complete();let f=this.fields();return "
    "this.weekYear(f[0]===1?f[1]:1-f[1],Math.floor((this.t+this.z.getOffset(this.t))/"
    "86400000));} "
    "weeks(y:number):number{return (this.weekStart(y+1,0)-this.weekStart(y,0))/7;} "
    "getWeeksInWeekYear():number{return "
    "this.weeks(this.getWeekYear());}isWeekDateSupported():boolean{return true;} "
    "setWeekDate(y:number,w:number,d:number):void{if(d<1||d>7||!this.lenient&&(w<1||w>"
    "this.weeks(y)))throw new Error('IllegalArgumentException');this.complete();let "
    "day=this.weekStart(y,0)+(w-1)*7+$modulo(d-this.first,7);this.setTimeInMillis(this."
    "z.resolve(day*86400000+$modulo(this.t+this.z.getOffset(this.t),86400000)));} "
    "getFirstDayOfWeek():number{return "
    "this.first;}setFirstDayOfWeek(v:number):void{this.first=v;}"
    "getMinimalDaysInFirstWeek():number{return "
    "this.minimal;}setMinimalDaysInFirstWeek(v:number):void{this.minimal=v;} "
    "isLenient():boolean{return "
    "this.lenient;}setLenient(b:boolean):void{this.lenient=b;} "
    "complete():void{if(!this.dirty)return;let "
    "f=this.pending,y=f[0]===1?f[1]:1-f[1];if(!this.lenient&&(f[1]<1||f[2]<0||f[2]>11||"
    "f[5]<1||f[5]>this.monthDays(y,f[2])||f[11]<0||f[11]>23||f[12]<0||f[12]>59||f[13]<"
    "0||f[13]>59||f[14]<0||f[14]>999))throw new Error('IllegalArgumentException'); "
    "let "
    "wall=this.start(y,f[2],f[5])*86400000+f[11]*3600000+f[12]*60000+f[13]*1000+f[14];"
    "this.t=this.z.resolve(wall);if(!this.lenient&&this.t+this.z.getOffset(this.t)!=="
    "wall)throw new Error('IllegalArgumentException');this.dirty=false;} "
    "getTimeInMillis():number{this.complete();return "
    "this.t;}setTimeInMillis(v:number):void{this.t=v;this.dirty=false;this.mask=131071;"
    "} "
    "getTime():$UtilDate{return new "
    "$UtilDate(this.getTimeInMillis());}setTime(d:$UtilDate):void{this.setTimeInMillis("
    "d.getTime());}toInstant():$Calendar{return "
    "$millisInstant(this.getTimeInMillis());}toZonedDateTime():any{return "
    "this.toInstant().atZone(this.z.toZoneId());} "
    "compareTo(c:$Gregorian):number{let "
    "t=this.getTimeInMillis(),v=c.getTimeInMillis();return t<v?-1:t>v?1:0;} "
    "after(c:any):boolean{return "
    "c!=null&&c.z!==undefined&&this.compareTo(c)>0;}before(c:any):boolean{return "
    "c!=null&&c.z!==undefined&&this.compareTo(c)<0;} "
    "hashCode():number{let "
    "flags=(this.lenient?1:0)|(this.first<<1)|(this.minimal<<4)|(this.z.hashCode()<<7);"
    "return "
    "this.getTime().hashCode()^flags^(Math.floor(this.change/86400000)+719163);} "
    "equals(c:any):boolean{return "
    "c!=null&&this.first===c.first&&this.minimal===c.minimal&&this.lenient===c.lenient&"
    "&this.change===c.change&&this.z.equals(c.z)&&this.compareTo(c)===0;} "
    "get(i:number):number{if(i<0||i>16)throw new "
    "Error('ArrayIndexOutOfBoundsException');this.complete();this.mask=131071;return "
    "this.fields()[i];}isSet(i:number):boolean{return (this.mask&(1<<i))!==0;} "
    "clear(i?:number):void{if(i===undefined){this.pending=[1,1970,0,1,1,1,1,5,1,0,0,0,"
    "0,0,0,0,0];this.dirty=true;this.mask=0;}else{this.set(i,i===1?1970:i===0||i===5?1:"
    "0);this.mask&=~(1<<i);}} "
    "set(...a:number[]):void{if(!this.dirty){this.pending=this.fields();this.dirty="
    "true;}let f=this.pending;if(a.length===2){let i=a[0],v=a[1];if(i<0||i>16)throw "
    "new Error('ArrayIndexOutOfBoundsException');this.mask|=1<<i;f[i]=v; "
    "if(i===9||i===10)f[11]=f[9]*12+f[10];if(i===11){f[9]=Math.floor(v/"
    "12);f[10]=v%12;} "
    "if(i===6){f[2]=0;f[5]=v;}if(i===3||i===4||i===7){let "
    "m=i===4?f[2]:0;f[5]=this.weekStart(f[1],m)-this.start(f[1],m,1)+1+(f[i===4?4:3]-1)"
    "*7+$modulo(f[7]-this.first,7);f[2]=m;}} "
    "else{this.set(1,a[0]);this.set(2,a[1]);this.set(5,a[2]);if(a.length>3){this.set("
    "11,a[3]);this.set(12,a[4]);}if(a.length>5)this.set(13,a[5]);}} "
    "getMinimum(i:number):number{return "
    "[0,1,0,1,0,1,1,1,1,0,0,0,0,0,0,-46800000,0][i];} "
    "getMaximum(i:number):number{return "
    "[1,292278994,11,53,6,31,366,7,6,1,11,23,59,59,999,50400000,7200000][i];} "
    "getGreatestMinimum(i:number):number{return "
    "this.getMinimum(i);}getLeastMaximum(i:number):number{return "
    "[1,292269054,11,50,3,28,355,7,3,1,11,23,59,59,999,50400000,1200000][i];} "
    "getActualMinimum(i:number):number{return "
    "i===4?Math.floor((this.start(this.get(1),this.get(2),1)-this.weekStart(this.get(1)"
    ",this.get(2)))/7)+1:this.getMinimum(i);} "
    "getActualMaximum(i:number):number{let y=this.get(1),m=this.get(2);if(i===5)return "
    "this.monthDays(y,m);if(i===6)return "
    "this.start(y+1,0,1)-this.start(y,0,1);if(i===3)return "
    "this.weeks(y);if(i===4)return "
    "Math.floor((this.start(y,m+1,1)-1-this.weekStart(y,m))/7)+1;if(i===8)return "
    "Math.floor((this.monthDays(y,m)-1-$modulo(this.get(5)-1,7))/7)+1;return "
    "this.getMaximum(i);} "
    "add(i:number,v:number):void{if(v===0)return;let "
    "f=this.get(i);if(i===1||i===2){let "
    "y=this.get(1),m=this.get(2)+(i===2?v:0),d=this.get(5);y+=(i===1?v:0)+Math.floor(m/"
    "12);m=$modulo(m,12);this.set(y,m,Math.min(d,this.monthDays(y,m)));} "
    "else "
    "if(i>=3&&i<=8)this.setTimeInMillis(this.z.resolve(this.t+this.z.getOffset(this.t)+"
    "86400000*v*(i===3||i===4||i===8?7:1)));else "
    "if(i>=9&&i<=14)this.setTimeInMillis(this.t+v*[43200000,3600000,3600000,60000,1000,"
    "1][i-9]);else if(i===0)this.set(0,Math.max(0,Math.min(1,f+v)));else throw new "
    "Error('IllegalArgumentException');this.complete();} "
    "roll(i:number,amount:any):void{let n=typeof "
    "amount==='boolean'?(amount?1:-1):amount,lo=this.getActualMinimum(i),hi=this."
    "getActualMaximum(i),v=lo+$modulo(this.get(i)-lo+n,hi-lo+1);if(i===1||i===2){let "
    "y=i===1?v:this.get(1),m=i===2?v:this.get(2);this.set(y,m,Math.min(this.get(5),"
    "this.monthDays(y,m)));}else this.set(i,v);this.complete();}} "
    "class $CalendarBuilder{ "
    "c:$Gregorian;instant:boolean;assigned:boolean;iso:boolean; "
    "constructor(){this.c=new "
    "$Gregorian();this.c.clear();this.instant=false;this.assigned=false;this.iso=false;"
    "} "
    "setCalendarType(s:string):$CalendarBuilder{if(s!=='gregorian'&&s!=='gregory'&&s!=="
    "'iso8601')throw new "
    "Error('IllegalArgumentException');this.iso=s==='iso8601';return this;} "
    "setTimeZone(z:$SimpleZone):$CalendarBuilder{this.c.setTimeZone(z);return this;} "
    "setLenient(v:boolean):$CalendarBuilder{this.c.setLenient(v);return this;} "
    "setInstant(t:any):$CalendarBuilder{if(this.assigned)throw new "
    "Error('IllegalStateException');this.instant=true;this.c.setTimeInMillis(typeof "
    "t==='number'?t:t.getTime());return this;} "
    "setWeekDefinition(first:number,min:number):$CalendarBuilder{if(first<1||first>7||"
    "min<1||min>7)throw new "
    "Error('IllegalArgumentException');this.c.first=first;this.c.minimal=min;return "
    "this;} "
    "set(i:number,v:number):$CalendarBuilder{if(this.instant)throw new "
    "Error('IllegalStateException');this.assigned=true;this.c.set(i,v);return this;} "
    "setFields(...a:any[]):$CalendarBuilder{let "
    "f=a.length===1?a[0]:a;if(f.length%2)throw new "
    "Error('IllegalArgumentException');for(let "
    "i=0;i<f.length;i+=2)this.set(f[i],f[i+1]);return this;} "
    "setDate(y:number,m:number,d:number):$CalendarBuilder{return "
    "this.set(1,y).set(2,m).set(5,d);} "
    "setTimeOfDay(h:number,m:number,s:number,ms?:number):$CalendarBuilder{return "
    "this.set(11,h).set(12,m).set(13,s).set(14,ms===undefined?0:ms);} "
    "setWeekDate(y:number,w:number,d:number):$CalendarBuilder{if(this.instant)throw "
    "new "
    "Error('IllegalStateException');this.assigned=true;this.c.setWeekDate(y,w,d);"
    "return this;} "
    "build():$Gregorian{let "
    "c=this.c.clone();if(this.iso){c.change=-9223372036854775808;c.first=2;c.minimal=4;"
    "}c.complete();return c;}} ";
