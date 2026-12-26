/* Japanese dates use Gregorian epoch days from 1873. Era starts also split
 * years, so day-of-year and year lengths use the nearest era boundary. */
static const char *japanese_call(Java *j) {
  const char *types[] = {"JapaneseChronology", "JapaneseDate", "JapaneseEra"};
  const char *eras[] = {"MEIJI", "TAISHO", "SHOWA", "HEISEI", "REIWA"};
  for (int i = 0; i < 3; i++) {
    Lexer look;
    const char *owner = format(j, "java.time.chrono.%s", types[i]);
    const char *name = sdk_member(j, owner, &look);
    if (!name) {
      continue;
    }
    const char *target = NULL;
    int call = token_is(&look, "(");
    if (!call && i == 0 && !strcmp(name, "INSTANCE")) {
      target = "$japanese";
    }
    if (!call && i == 2) {
      for (int n = 0; n < 5; n++) {
        if (!strcmp(name, eras[n])) {
          target = format(j, "$jpEras[%d]", n);
        }
      }
    }
    if (call && i == 1 &&
        (!strcmp(name, "of") || !strcmp(name, "from") || !strcmp(name, "now"))) {
      target = !strcmp(name, "now") ? "$japanese.dateNow" : "$japanese.date";
    }
    if (call && i == 2 &&
        (!strcmp(name, "of") || !strcmp(name, "valueOf") || !strcmp(name, "values"))) {
      target = "$jpEra";
    }
    if (!target) {
      continue;
    }
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    j->calendar |= 1;
    write_word(j, target);
    if (call) {
      argument_list(j, i == 2 ? format(j, "'%s'", name) : NULL);
    }
    return owner;
  }
  return NULL;
}

static const char japanese_support[] =
    "class $JapaneseEra{ "
    "k:string;v:number;title:string;y:number;m:number;d:number; "
    "constructor(v:number,title:string,y:number,m:number,d:number){this.k='JapaneseEra'"
    ";this.v=v;this.title=title;this.y=y;this.m=m;this.d=d;} "
    "getDisplayName(s:any,l:any):string{if(l.getLanguage()!=='en')throw new "
    "Error('Unsupported era locale');return "
    "s.ordinal()>=4?this.title.charAt(0):this.v===0?'Taishō':this.v===1?'Shōwa':this."
    "title;} "
    "start():number{return $epoch(this.y,this.m,this.d);}getValue():number{return "
    "this.v;}toString():string{return this.title;} "
    "isSupported(f:any):boolean{return "
    "f!=null&&f.name()==='ERA';}range(f:any):any{if(!this.isSupported(f))throw new "
    "Error('UnsupportedTemporalTypeException');return $range(-1,3);} "
    "getLong(f:any):number{this.range(f);return this.v;}get(f:any):number{return "
    "this.getLong(f);}query(q:any):any{return "
    "q.queryFrom(this);}adjustInto(t:any):any{return "
    "t.with($chronoField('ERA'),this.v);}} "
    "const $jpEras=[new $JapaneseEra(-1,'Meiji',1868,1,1),new "
    "$JapaneseEra(0,'Taisho',1912,7,30),new $JapaneseEra(1,'Showa',1926,12,25),new "
    "$JapaneseEra(2,'Heisei',1989,1,8),new $JapaneseEra(3,'Reiwa',2019,5,1)]; "
    "function $jpEra(f:string,v?:any):any{if(f==='values')return "
    "$jpEras.slice();for(let e of $jpEras){if(f==='of'?e.v===v:e.title===v)return "
    "e;}throw new Error(f==='of'?'DateTimeException':'IllegalArgumentException');} "
    "class $JapaneseChronology extends $Chronology{ "
    "constructor(){super('Japanese','japanese',0);} "
    "eraOf(v:number):any{return $jpEra('of',v);}eras():any{return new "
    "$EraList($jpEras.slice());} "
    "prolepticYear(e:any,y:number):number{if(!(e instanceof $JapaneseEra))throw new "
    "Error('ClassCastException');let "
    "v=e.y+y-1;if(y<1||v>999999999||e.v<3&&v>$jpEras[e.v+2].y)throw new "
    "Error('DateTimeException');return v;} "
    "wrap(d:any):any{return new "
    "$JapaneseDate(this,d);}period(y:number,m:number,d:number):any{return new "
    "$EraPeriod(this,new $Period(y,m,d));} "
    "date(...a:any[]):any{if(a.length===1)return "
    "this.dateEpochDay(a[0].toEpochDay());let "
    "y=a.length===4?this.prolepticYear(a[0],a[1]):a[0],d=this.wrap(new "
    "$Calendar('LocalDate',y,a[a.length-2],a[a.length-1],0,0,0));if(a.length===4&&d.e!="
    "=a[0])throw new Error('DateTimeException');return d;} "
    "dateYearDay(...a:any[]):any{if(a.length===2)return "
    "this.wrap($yearDay(a[0],a[1]));let "
    "e=a[0],y=this.prolepticYear(e,a[1]),start=Math.max(e.start(),$epoch(y,1,1)),d="
    "this.dateEpochDay(start+a[2]-1);if(d.e!==e||d.y!==y||a[2]<1)throw new "
    "Error('DateTimeException');return d;} "
    "localDateTime(t:any):any{this.date(t);return new "
    "$EraDateTime(this,t.asType('LocalDateTime'));} "
    "range(f:any):any{let n=f.name();if(n==='YEAR')return "
    "$range(1873,999999999);if(n==='YEAR_OF_ERA')return "
    "$range(1,15,999997980);if(n==='ERA')return "
    "$range(-1,3);if(n==='DAY_OF_YEAR')return "
    "$range(1,7,366);if(n.startsWith('ALIGNED_'))throw new "
    "Error('UnsupportedTemporalTypeException');return f.range();}} "
    "const $japanese=new $JapaneseChronology(); "
    "class $JapaneseDate extends $EraDate{ "
    "e:any; "
    "constructor(c:any,d:any){super(c,d);if(d.y<1873)throw new "
    "Error('DateTimeException');let day=d.toEpochDay();for(let e of "
    "$jpEras){if(day>=e.start())this.e=e;}} "
    "getEra():any{return this.e;}first():number{return "
    "Math.max(this.e.start(),$epoch(this.y,1,1));} "
    "lengthOfYear():number{let "
    "end=$epoch(this.y+1,1,1);if(this.e.v<3)end=Math.min(end,$jpEras[this.e.v+2].start("
    "));return end-this.first();} "
    "isSupported(f:any):boolean{return "
    "this.iso.isSupported(f)&&!f.name().startsWith('ALIGNED_');} "
    "range(f:any):any{if(!this.isSupported(f))throw new "
    "Error('UnsupportedTemporalTypeException');let "
    "n=f.name();if(n==='DAY_OF_YEAR')return "
    "$range(1,this.lengthOfYear());if(n==='YEAR_OF_ERA')return "
    "$range(1,this.e.v===3?292278994-this.e.y+1:$jpEras[this.e.v+2].y-this.e.y+1);"
    "return n==='DAY_OF_MONTH'?this.iso.range(f):this.c.range(f);} "
    "getLong(f:any):number{if(!this.isSupported(f))throw new "
    "Error('UnsupportedTemporalTypeException');let n=f.name();if(n==='ERA')return "
    "this.e.v;if(n==='YEAR_OF_ERA')return "
    "this.y-this.e.y+1;if(n==='DAY_OF_YEAR')return "
    "this.toEpochDay()-this.first()+1;return this.iso.getLong(f);} "
    "with(f:any,v?:number):any{if(v===undefined){if(f instanceof $JapaneseDate)return "
    "f;return f.adjustInto(this);}let n=f.name();if(this.getLong(f)===v)return "
    "this;this.c.range(f).checkValidValue(v,f);if(n==='ERA'||n==='YEAR_OF_ERA'){let "
    "y=this.c.prolepticYear(n==='ERA'?this.c.eraOf(v):this.e,n==='ERA'?this.y-this.e.y+"
    "1:v);return this.c.wrap(this.iso.withYear(y));}return "
    "this.c.wrap(this.iso.with(f,v));} "
    "plus(v:any,u?:any):any{if(u===undefined)return "
    "v.addTo(this);if(u.name()==='ERAS')return "
    "this.with($chronoField('ERA'),this.e.v+v);return "
    "this.c.wrap(this.iso.plus(v,u));} "
    "toString():string{return 'Japanese '+this.e.title+' "
    "'+(this.y-this.e.y+1)+'-'+$pad(this.iso.m,2)+'-'+$pad(this.iso.d,2);}} ";
