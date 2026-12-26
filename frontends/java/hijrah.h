/* JDK 21 Umm al-Qura month lengths (AH 1300..1600). Each bit is the
 * excess over 29 days, least significant bit first. Reproduce with
 * tests/coverage/java/HijrahData.java. Search year starts, then at most
 * twelve months. Keep the Gregorian epoch day for chronology interop. */
static const char *hijrah_call(Java *j) {
  const char *type = "java.time.chrono.HijrahChronology";
  Lexer look;
  const char *m = sdk_member(j, type, &look), *target = NULL;
  if (m && !strcmp(m, "INSTANCE")) {
    target = "$hijrah";
  } else {
    type = "java.time.chrono.HijrahDate";
    m = sdk_call(j, type, &look);
    if (!m || (strcmp(m, "of") && strcmp(m, "from") && strcmp(m, "now"))) {
      return NULL;
    }
    target = !strcmp(m, "now") ? "$hijrah.dateNow" : "$hijrah.date";
  }
  while (j->l.token.start < look.token.start) {
    next(j);
  }
  j->calendar |= 64;
  write_word(j, target);
  if (token_is(&look, "(")) {
    arguments(j);
  }
  return type;
}

static const char hijrah_support[] =
    "const "
    "$hijrahMasks=[1365,683,2359,694,1398,876,2901,2730,2390,1182,2397,698,1461,938,"
    "2891,2710,1326,685,1389,2906,1874,3877,3722,3350,2646,2741,1716,3497,2962,2853,"
    "1611,2715,858,1753,1492,3493,3402,2709,1334,2421,756,1769,1748,1705,1333,605,1213,"
    "2490,948,2921,2858,2645,1197,2653,730,1753,3754,3732,3370,3158,1198,2669,1386,"
    "3413,3402,2707,1323,2651,1338,1717,3753,3410,3369,2645,1197,1389,2794,1764,3793,"
    "3490,2730,2394,730,1465,2994,1892,1737,1365,683,1243,2746,1460,3497,3410,2725,"
    "2349,621,2285,730,2773,2725,2635,1175,2359,694,2421,3433,3410,3221,2347,603,1243,"
    "2517,1490,3493,3402,2709,1357,2733,938,3026,3012,2953,2709,1325,1453,2922,1748,"
    "3529,3474,2726,2390,686,1389,874,2901,2730,2381,1181,2397,698,1461,1450,3413,2714,"
    "2350,622,1373,2778,1748,1701,2855,2637,1197,1389,2906,1876,3913,3730,3366,2646,"
    "854,1717,2986,2962,2853,1675,2715,1370,2778,1460,3497,2898,2714,1334,630,1397,"
    "2802,1748,1705,1365,685,1213,2490,1396,2921,2898,2709,1325,2653,1242,2777,1714,"
    "3733,3626,3222,2350,2733,1386,3429,3402,3349,1579,3163,1338,1717,3506,3428,3369,"
    "2645,1197,2413,2794,1768,3793,3492,3402,2666,730,1465,2930,2920,1745,1621,1195,"
    "2395,698,1461,3497,3410,3238,2382,1134,2397,1242,2773,2730,2637,1179,2359,1206,"
    "2421,3434,3410,2725,2379,683,1371,2777,1490,3525,3474,2853,1365,2741,1460,2985,"
    "1954,1861,1427,2731,1238,2518,1490,2981,2890,2709,1197,349,733,2522,1460,1449,"
    "1325,603,2231,374,1389,2922,2762,2710,1323,347,699,1462,3498,2964,3398,2701,1325,"
    "2717,1370,1877,1865,3859,3658,2710,1366,1717,2986,2964]; "
    "function "
    "$lunarLength(y:number,m:number):number{if(y<1300||y>1600||m<1||m>12)throw new "
    "Error('DateTimeException');return 29+(($hijrahMasks[y-1300]>>(m-1))&1);} "
    "class $LunarChronology extends $Chronology{ "
    "starts:number[]=[]; "
    "constructor(){super('Hijrah-umalqura','islamic-umalqura',1);let "
    "epoch=-31826;for(let y=1300;y<=1600;y++){this.starts.push(epoch);for(let "
    "m=1;m<=12;m++)epoch+=$lunarLength(y,m);}this.starts.push(epoch);} "
    "isIsoBased(){return false;} "
    "isLeapYear(y:number){return "
    "y>=1300&&y<=1600&&this.starts[y-1299]-this.starts[y-1300]===355;} "
    "eraOf(v:number):any{if(v!==1)throw new Error('DateTimeException');return "
    "$hijrahEras()[0];} "
    "eras():any{return new $EraList($hijrahEras());} "
    "prolepticYear(e:any,y:number){if(e!==this.eraOf(1))throw new "
    "Error('ClassCastException');return y;} "
    "range(f:any):any{const n=f.name();if(n==='ERA')return "
    "$range(1,1);if(n==='YEAR'||n==='YEAR_OF_ERA')return "
    "$range(1300,1600);if(n==='DAY_OF_MONTH')return "
    "$range(1,29,30);if(n==='DAY_OF_YEAR')return "
    "$range(1,355);if(n==='ALIGNED_WEEK_OF_MONTH')return $range(1,5);return "
    "f.range();} "
    "wrap(d:any):any{return this.dateEpochDay(d.toEpochDay());} "
    "dateEpochDay(day:number):any{if(day<this.starts[0]||day>=this.starts[301])throw "
    "new Error('DateTimeException');let a=0,b=301;while(a+1<b){const "
    "mid=(a+b)>>1;if(this.starts[mid]<=day)a=mid;else b=mid;} "
    "const y=a+1300;let "
    "m=1,d=day-this.starts[a]+1;while(d>$lunarLength(y,m)){d-=$lunarLength(y,m);m++;}"
    "return new $LunarDate(this,day,y,m,d);} "
    "dateYearDay(...a:any[]):any{const "
    "y=a.length===3?this.prolepticYear(a[0],a[1]):a[0],n=a[a.length-1];if(y<1300||y>"
    "1600||n<1||n>(this.isLeapYear(y)?355:354))throw new "
    "Error('DateTimeException');return this.dateEpochDay(this.starts[y-1300]+n-1);} "
    "date(...a:any[]):any{if(a.length===1)return "
    "this.dateEpochDay(a[0].toEpochDay());const "
    "y=a.length===4?this.prolepticYear(a[0],a[1]):a[0],m=a[a.length-2],d=a[a.length-1];"
    "if(d<1||d>$lunarLength(y,m))throw new Error('DateTimeException');let "
    "day=this.starts[y-1300]+d-1;for(let i=1;i<m;i++)day+=$lunarLength(y,i);return new "
    "$LunarDate(this,day,y,m,d);} "
    "} "
    "class $LunarDate extends $EraDate{ "
    "m:number;d:number;calendar:any; "
    "constructor(c:any,epoch:number,y:number,m:number,d:number){super(c,$dateEPOCH."
    "plusDays(epoch));this.calendar=c;this.y=y;this.m=m;this.d=d;} "
    "lengthOfMonth(){return $lunarLength(this.y,this.m);}lengthOfYear(){return "
    "this.isLeapYear()?355:354;}isLeapYear(){return this.c.isLeapYear(this.y);} "
    "dayOfYear(){return this.toEpochDay()-this.calendar.starts[this.y-1300]+1;} "
    "getLong(f:any):number{const k=f.name();if(k==='YEAR'||k==='YEAR_OF_ERA')return "
    "this.y;if(k==='ERA')return 1;if(k==='DAY_OF_YEAR')return "
    "this.dayOfYear();if(k==='DAY_OF_MONTH')return "
    "this.d;if(k==='MONTH_OF_YEAR')return this.m;if(k==='PROLEPTIC_MONTH')return "
    "this.y*12+this.m-1;if(k==='ALIGNED_WEEK_OF_YEAR'||k==='ALIGNED_WEEK_OF_MONTH')"
    "return "
    "Math.floor(((k.endsWith('YEAR')?this.dayOfYear():this.d)-1)/"
    "7)+1;if(k==='ALIGNED_DAY_OF_WEEK_IN_MONTH'||k==='ALIGNED_DAY_OF_WEEK_IN_YEAR')"
    "return ((k.endsWith('YEAR')?this.dayOfYear():this.d)-1)%7+1;return "
    "this.iso.getLong(f);} "
    "range(f:any):any{const n=f.name();if(n==='DAY_OF_MONTH')return "
    "$range(1,this.lengthOfMonth());if(n==='DAY_OF_YEAR')return "
    "$range(1,this.lengthOfYear());return this.c.range(f);} "
    "withVariant(c:any):any{return "
    "c===this.c?this:c.date(this.y,this.m,Math.min(this.d,c.date(this.y,this.m,1)."
    "lengthOfMonth()));} "
    "shift(months:number):any{const "
    "n=this.y*12+this.m-1+months,y=Math.floor(n/12),m=n%12+1;return "
    "this.c.date(y,m,Math.min(this.d,$lunarLength(y,m)));} "
    "with(f:any,v?:number):any{if(v===undefined){if(f instanceof "
    "$DateAdjuster){if(f.n==='lastDayOfMonth')return "
    "this.c.date(this.y,this.m,this.lengthOfMonth());if(f.n==='firstDayOfMonth')return "
    "this.c.date(this.y,this.m,1);if(f.n==='firstDayOfNextMonth')return "
    "this.c.date(this.y,this.m,1).shift(1);if(f.n==='lastDayOfYear')return "
    "this.c.dateYearDay(this.y,this.lengthOfYear());if(f.n==='firstDayOfYear')return "
    "this.c.date(this.y,1,1);if(f.n==='firstDayOfNextYear')return "
    "this.c.date(this.y+1,1,1);}return f.adjustInto(this);}const "
    "k=f.name();this.c.range(f).checkValidValue(v,f);if(k==='EPOCH_DAY')return "
    "this.c.dateEpochDay(v);if(k==='DAY_OF_MONTH')return "
    "this.c.date(this.y,this.m,Math.min(v,this.lengthOfMonth()));if(k==='DAY_OF_YEAR')"
    "return this.c.dateYearDay(this.y,Math.min(v,this.lengthOfYear()));const "
    "delta=v-this.getLong(f);if(k==='MONTH_OF_YEAR'||k==='PROLEPTIC_MONTH')return "
    "this.shift(delta);if(k==='YEAR'||k==='YEAR_OF_ERA')return "
    "this.shift(delta*12);if(k==='ERA')return this;return "
    "this.c.dateEpochDay(this.toEpochDay()+delta*(k.startsWith('ALIGNED_WEEK')?7:1));} "
    "plus(v:any,u?:any):any{if(u===undefined){if(v.c!==this.c)throw new "
    "Error('DateTimeException');return "
    "this.shift(v.p.y*12+v.p.m).plus(v.p.d,$chronoUnit('DAYS'));}const "
    "k=u.name();if(k==='DAYS'||k==='WEEKS')return "
    "this.c.dateEpochDay(this.toEpochDay()+v*(k==='DAYS'?1:7));const "
    "n=['MONTHS','YEARS','DECADES','CENTURIES','MILLENNIA'].indexOf(k);if(n<0)throw "
    "new Error('UnsupportedTemporalTypeException');return "
    "this.shift(v*[1,12,120,1200,12000][n]);} "
    "minus(v:any,u?:any):any{return "
    "u===undefined?this.plus(v.negated()):this.plus(-v,u);} "
    "until(other:any,u?:any):any{const b=this.c.date(other);let "
    "months=(b.y-this.y)*12+b.m-this.m,days=b.d-this.d;if(u!==undefined){const "
    "k=u.name();if(k==='DAYS'||k==='WEEKS')return this.iso.until(b.iso,u);const "
    "n=['MONTHS','YEARS','DECADES','CENTURIES','MILLENNIA'].indexOf(k);if(n<0)throw "
    "new Error('UnsupportedTemporalTypeException');return "
    "Math.trunc((months*32+days)/32/[1,12,120,1200,12000][n]);} "
    "if(months>0&&days<0){months--;days=b.toEpochDay()-this.shift(months).toEpochDay();"
    "}else if(months<0&&days>0){months++;days-=b.lengthOfMonth();}return "
    "this.c.period(Math.trunc(months/12),months%12,days);} "
    "hashCode():number{return "
    "$zoneHash(this.c.id)^((this.y&-2048)^(this.y<<11)^(this.m<<6)^this.d);} "
    "toString(){return this.c.id+' AH '+this.y+'-'+$pad(this.m,2)+'-'+$pad(this.d,2);} "
    "} "
    "const $hijrah=new $LunarChronology(); "
    "$additionalChronologies.push($hijrah); ";
