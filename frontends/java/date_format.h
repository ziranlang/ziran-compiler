/* Use the existing java.util adapter for Gregorian fields and time zones. */
static const char *date_format_call(Java *j) {
  Lexer look = j->l;
  /* sdk_constructor owns the actual call. Request the calendar adapter only
   * for date constructors, leaving numeric formatting independent. */
  if (token_take(&look, "new")) {
    if (look.token.kind != TOK_NAME) {
      return NULL;
    }
    Name *import = lookup(j->declared_types, look.token.text);
    if (import && import->type) {
      if (!strcmp(import->type, "java.text.SimpleDateFormat") ||
          !strcmp(import->type, "java.text.DateFormatSymbols")) {
        j->calendar |= 6;
      }
    } else if (token_take(&look, "java") && token_take(&look, ".") &&
               token_take(&look, "text") && token_take(&look, ".") &&
               (token_is(&look, "SimpleDateFormat") ||
                token_is(&look, "DateFormatSymbols"))) {
      j->calendar |= 6;
    }
    return NULL;
  }
  const char *owner = "java.text.DateFormat";
  const char *m = sdk_call(j, owner, &look);
  const char *target = "$dateFactory", *first = NULL;
  if (m && (!strcmp(m, "getInstance") || !strcmp(m, "getDateInstance") ||
            !strcmp(m, "getTimeInstance") || !strcmp(m, "getDateTimeInstance"))) {
    first = format(j, "'%s'", m);
  } else if ((m = sdk_call(j, "java.text.DateFormatSymbols", &look)) &&
             !strcmp(m, "getInstance")) {
    owner = "java.text.DateFormatSymbols";
    target = "new $DateSymbols";
  } else if ((m = sdk_call(j, "java.text.DateFormat.Field", &look)) &&
             !strcmp(m, "ofCalendarField")) {
    owner = "java.text.DateFormat.Field";
    target = "$calendarAttribute";
    const char *names[] = {"ERA",
                           "YEAR",
                           "MONTH",
                           "WEEK_OF_YEAR",
                           "WEEK_OF_MONTH",
                           "DAY_OF_MONTH",
                           "DAY_OF_YEAR",
                           "DAY_OF_WEEK",
                           "DAY_OF_WEEK_IN_MONTH",
                           "AM_PM",
                           "HOUR0",
                           "HOUR_OF_DAY0",
                           "MINUTE",
                           "SECOND",
                           "MILLISECOND",
                           NULL};
    const char *items = "";
    for (int i = 0; names[i]; i++) {
      Name *item = sdk_descriptor(j, format(j, "%s.%s", owner, names[i]));
      items = format(j, "%s%s%s", items, i ? "," : "", item->type);
    }
    first = format(j, "[%s]", items);
  } else {
    return NULL;
  }
  while (j->l.token.start < look.token.start) {
    next(j);
  }
  j->calendar |= 6;
  j->text_format = 1;
  write_word(j, target);
  argument_list(j, first);
  return owner;
}

/* Tokenize once for both formatting and parsing. Numeric positions refer to
 * DateFormat field IDs, distinct from the Gregorian calendar field IDs. */
static const char date_format_support[] =
    "const $dateLetters='GyMdkHmsSEDFwWahKzZYuXL'; "
    "const $calFields=[0,1,2,5,-1,11,12,13,14,7,6,8,3,4,9,-1,10,-1,-1,1,7,-1,2]; "
    "const $dateNames='era|year|month|day of month|hour of day 1|hour of "
    "day|minute|second|millisecond|day of week|day of year|day of week in month|week "
    "of year|week of month|am pm|hour 1|hour|time zone'.split('|'); "
    "function $calendarAttribute(fields:any[],i:number):any{if(i<0||i>16)throw new "
    "Error('IllegalArgumentException');return i>14?null:fields[i];} "
    "class $DateSymbols { "
    " data:string[][];letters='GyMdkHmsSEDFwWahKzZ';region:string; "
    " constructor(l:any=null){ "
    " const lang=l===null?'en':l.getLanguage();const "
    "country=l===null?'US':l.getCountry();if(country!==''&&!(lang==='en'&&(country==='"
    "US'||country==='GB')||lang==='fr'&&country==='FR'||lang==='de'&&country==='DE'))"
    "throw new Error('Unsupported date "
    "locale');this.region=lang==='en'&&country==='GB'?'gb':lang; "
    " let rows:string[]=[]; "
    " if(lang==='en')rows=['January|February|March|April|May|June|July|August|"
    "September|October|November|December|','Jan|Feb|Mar|Apr|May|Jun|Jul|Aug|Sep|Oct|"
    "Nov|Dec|','|Sunday|Monday|Tuesday|Wednesday|Thursday|Friday|Saturday','|Sun|Mon|"
    "Tue|Wed|Thu|Fri|Sat','BC|AD','AM|PM']; "
    " else "
    "if(lang==='de')rows=['Januar|Februar|März|April|Mai|Juni|Juli|August|September|"
    "Oktober|November|Dezember|','Jan.|Feb.|März|Apr.|Mai|Juni|Juli|Aug.|Sept.|Okt.|"
    "Nov.|Dez.|','|Sonntag|Montag|Dienstag|Mittwoch|Donnerstag|Freitag|Samstag','|So.|"
    "Mo.|Di.|Mi.|Do.|Fr.|Sa.','v. Chr.|n. Chr.','AM|PM']; "
    " else "
    "if(lang==='fr')rows=['janvier|février|mars|avril|mai|juin|juillet|août|septembre|"
    "octobre|novembre|décembre|','janv.|févr.|mars|avr.|mai|juin|juil.|août|sept.|oct.|"
    "nov.|déc.|','|dimanche|lundi|mardi|mercredi|jeudi|vendredi|samedi','|dim.|lun.|"
    "mar.|mer.|jeu.|ven.|sam.','av. J.-C.|ap. J.-C.','AM|PM']; "
    " else throw new Error('Unsupported date locale'); "
    " this.data=[];for(let "
    "i=0;i<rows.length;i++)this.data.push(rows[i].split('|'));if(this.region==='gb'){"
    "this.data[1][8]='Sept';this.data[5]=['am','pm'];} "
    " } "
    " getLocalPatternChars(){return "
    "this.letters;}setLocalPatternChars(v:string){this.letters=v;} "
    " clone():$DateSymbols{const s=new "
    "$DateSymbols();s.region=this.region;s.letters=this.letters;for(let "
    "i=0;i<this.data.length;i++)s.data[i]=this.data[i].slice();return s;} "
    " equals(o:any):boolean{if(!(o instanceof "
    "$DateSymbols)||o.letters!==this.letters||o.region!==this.region)return "
    "false;for(let i=0;i<this.data.length;i++){const "
    "a=this.data[i],b=o.data[i];if(a.length!==b.length)return false;for(let "
    "j=0;j<a.length;j++)if(a[j]!==b[j])return false;}return true;} "
    " getMonths():string[]{return "
    "this.data[0].slice();}setMonths(v:string[]):void{this.data[0]=v.slice();} "
    " getShortMonths():string[]{return "
    "this.data[1].slice();}setShortMonths(v:string[]):void{this.data[1]=v.slice();} "
    " getWeekdays():string[]{return "
    "this.data[2].slice();}setWeekdays(v:string[]):void{this.data[2]=v.slice();} "
    " getShortWeekdays():string[]{return "
    "this.data[3].slice();}setShortWeekdays(v:string[]):void{this.data[3]=v.slice();} "
    " getEras():string[]{return "
    "this.data[4].slice();}setEras(v:string[]):void{this.data[4]=v.slice();} "
    " getAmPmStrings():string[]{return "
    "this.data[5].slice();}setAmPmStrings(v:string[]):void{this.data[5]=v.slice();} "
    "} "
    "function $dateFactory(m:string,...a:any[]):$DatePrinter{ "
    " const both=m==='getDateTimeInstance'||m==='getInstance';const n=both?2:1;const "
    "locale=a.length>n?a[n]:null;const s=new $DateSymbols(locale);const "
    "us=s.region==='en',de=s.region==='de',fr=s.region==='fr'; "
    " const dates=us?['EEEE, MMMM d, y','MMMM d, y','MMM d, y','M/d/yy']:de?['EEEE, d. "
    "MMMM y','d. MMMM y','dd.MM.y','dd.MM.yy']:[fr?'EEEE d MMMM y':'EEEE, d MMMM y','d "
    "MMMM y','d MMM y','dd/MM/y']; "
    " const times=us?['h:mm:ss a zzzz','h:mm:ss a z','h:mm:ss a','h:mm a']:['HH:mm:ss "
    "zzzz','HH:mm:ss z','HH:mm:ss','HH:mm']; "
    " const "
    "d=a.length?a[0]:m==='getInstance'?3:2,t=both&&a.length?a[1]:d;if(d<0||t<0||d>3||t>"
    "3)throw new Error('IllegalArgumentException'); "
    " return new $DatePrinter(both?dates[d]+(fr&&d===3?' ':', "
    "')+times[t]:m==='getTimeInstance'?times[t]:dates[d],s); "
    "} "
    "function $datePad(v:number,n:number):string{let "
    "s=String(v);while(s.length<n)s='0'+s;return s;} "
    "class $DatePrinter { "
    " cal=new $Gregorian();sym:$DateSymbols;num:any=new "
    "$Decimal('0');pattern='';parts:string[]=[];codes:number[]=[];pivot:number; "
    " constructor(p:string='M/d/yy, h:mm a',s:any=null){this.sym=s instanceof "
    "$DateSymbols?s.clone():new "
    "$DateSymbols(s);if(this.sym.region!=='en'){this.cal.first=2;this.cal.minimal=4;}"
    "this.num.setParseIntegerOnly(true);this.cal.add(1,-80);this.pivot=this.cal."
    "getTimeInMillis();this.applyPattern(p);} "
    " getCalendar(){return this.cal;}setCalendar(c:$Gregorian){this.cal=c;} "
    " getNumberFormat(){return this.num;}setNumberFormat(n:any){this.num=n;} "
    " getTimeZone(){return "
    "this.cal.getTimeZone();}setTimeZone(z:$SimpleZone){this.cal.setTimeZone(z);} "
    " isLenient(){return "
    "this.cal.isLenient();}setLenient(b:boolean){this.cal.setLenient(b);} "
    " get2DigitYearStart(){return new "
    "$UtilDate(this.pivot);}set2DigitYearStart(d:$UtilDate){this.pivot=d.getTime();} "
    " getDateFormatSymbols(){return "
    "this.sym.clone();}setDateFormatSymbols(s:$DateSymbols){this.sym=s.clone();} "
    " clone():$DatePrinter{const f=new "
    "$DatePrinter(this.pattern,this.sym);f.cal=this.cal.clone();f.num=this.num.clone();"
    "f.pivot=this.pivot;return f;} "
    " equals(o:any):boolean{return o instanceof "
    "$DatePrinter&&o.pattern===this.pattern&&o.sym.equals(this.sym)&&o.isLenient()==="
    "this.isLenient()&&this.getTimeZone().equals(o.getTimeZone())&&this.num.equals(o."
    "num)&&o.cal.first===this.cal.first&&o.cal.minimal===this.cal.minimal;} "
    " hashCode():number{let h=0;for(let "
    "i=0;i<this.pattern.length;i++)h=(31*h+this.pattern.charCodeAt(i))|0;return h;} "
    " toPattern(){return this.pattern;} "
    " translate(p:string,from:string,to:string):string{let q=false,r='';for(let "
    "i=0;i<p.length;i++){const c=p.charAt(i);if(c===\"'\")q=!q;const "
    "k=from.indexOf(c);r+=!q&&k>=0&&k<to.length?to.charAt(k):c;}return r;} "
    " toLocalizedPattern(){return "
    "this.translate(this.pattern,$dateLetters,this.sym.letters);} "
    " applyLocalizedPattern(p:string){this.applyPattern(this.translate(p,this.sym."
    "letters,$dateLetters));} "
    " applyPattern(p:string):void{ "
    " const parts:string[]=[],codes:number[]=[];let q=false,literal=''; "
    " for(let i=0;i<p.length;i++){const "
    "c=p.charAt(i);if(c===\"'\"){if(p.charAt(i+1)===c){literal+=c;i++;}else "
    "q=!q;continue;} "
    " const "
    "k=$dateLetters.indexOf(c);if(q||k<0){if(!q&&((c>='A'&&c<='Z')||(c>='a'&&c<='z')))"
    "throw new Error('Illegal pattern character');literal+=c;continue;} "
    " if(literal.length){parts.push(literal);codes.push(-1);literal='';}const "
    "start=i;while(p.charAt(i+1)===c)i++;if(c==='X'&&i-start>2)throw new "
    "Error('Invalid ISO offset');parts.push(p.substring(start,i+1));codes.push(k);} "
    " if(q)throw new Error('Unterminated "
    "quote');if(literal.length){parts.push(literal);codes.push(-1);}this.pattern=p;"
    "this.parts=parts;this.codes=codes;} "
    " digits(v:number,n:number):string{this.num.setMinimumIntegerDigits(n);this.num."
    "setMaximumIntegerDigits(2147483647);return this.num.format(v);} "
    " field(k:number,n:number,f:number[]):string{ "
    " const v=f[$calFields[k]],s=this.sym.data; "
    " if(k===0)return s[4][v];if(k===9)return s[n>=4?2:3][v];if(k===14)return s[5][v]; "
    " if(k===2||k===22)return n>=3?s[n>=4?0:1][v]:this.digits(v+1,n); "
    " if(k===1||k===19){const y=k===1?v:this.cal.getWeekYear();return "
    "this.digits(n===2?y%100:y,n);} "
    " if(k===4)return this.digits(f[11]||24,n);if(k===15)return "
    "this.digits(f[10]||12,n);if(k===20)return this.digits(v===1?7:v-1,n); "
    " if(k===17||k===18||k===21){const m=(f[15]+f[16])/60000;const "
    "id=this.cal.z.getID();if(k===17){if(id==='UTC')return "
    "n<4?'UTC':this.sym.region==='fr'?'temps universel "
    "coordonné':this.sym.region==='de'?'Koordinierte Weltzeit':'Coordinated Universal "
    "Time';if(id==='GMT')return n<4?'GMT':'Greenwich Mean "
    "Time';if(this.cal.z.host)throw new Error('Host zone names unavailable');} "
    " if(k===21&&m===0)return 'Z';const "
    "h=$datePad(Math.floor(Math.abs(m)/60),2);return "
    "(k===17?'GMT':'')+(m<0?'-':'+')+h+(k===21&&n===1?'':(k===17||k===21&&n===3?':':'')"
    "+$datePad(Math.abs(m)%60,2));} "
    " return this.digits(v,n); "
    " } "
    " format(d:any,...a:any[]):any{ "
    " this.cal.setTimeInMillis(typeof d==='number'?d:d.getTime());const "
    "f=this.cal.fields();const pos=a.length>1?a[1]:null;let found=false,out='';const "
    "off=a.length?a[0].length():0;if(pos!==null){pos.start=0;pos.end=0;} "
    " for(let i=0;i<this.parts.length;i++){const "
    "p=this.parts[i],k=this.codes[i],start=out.length;out+=k<0?p:this.field(k,p.length,"
    "f);const attr=k===18||k===21?17:k===19?1:k===20?9:k===22?2:k; "
    " if(pos!==null&&!found&&k>=0&&(pos.attr===null?pos.n===attr:pos.attr.c==='java."
    "text.DateFormat$Field'&&pos.attr.n===$dateNames[attr])){pos.start=off+start;pos."
    "end=off+out.length;found=true;}} "
    " return a.length?a[0].append(out):out; "
    " } "
    " parseObject(s:string,...a:any[]):any{return this.parse(s,...a);} "
    " parse(s:string,...args:any[]):any{ "
    " const pos=args.length?args[0]:new $ParsePos(0);let i=pos.i;const "
    "c=this.cal.clone();c.clear();let shortYear=false;let "
    "weekday=0,weekYear=-1,week=-1,ordinal=-1; "
    " try{ "
    " for(let j=0;j<this.parts.length;j++){ "
    " const p=this.parts[j],k=this.codes[j],n=p.length;if(k<0){for(let "
    "a=0;a<n;a++){if(s.charAt(i)!==p.charAt(a))throw new "
    "Error('literal');i++;}continue;} "
    " while(s.charAt(i)===' '||s.charAt(i)==='\\t')i++;const start=i;let "
    "v=0,field=$calFields[k]; "
    " if(k===0||k===9||k===14||(k===2||k===22)&&n>=3){const "
    "group=k===0?4:k===14?5:k===9?2:0;let best=0;for(let "
    "g=group;g<=group+(group<4?1:0);g++){const names=this.sym.data[g];for(let "
    "a=0;a<names.length;a++){const "
    "label=names[a];if(label.length>best&&s.substring(i,i+label.length).toLowerCase()=="
    "=label.toLowerCase()){best=label.length;v=a;}}}if(!best)throw new "
    "Error('name');i+=best; "
    " }else if(k===17||k===18||k===21){let m=0;const "
    "prefix=s.substring(i,i+3).toUpperCase();if(k===21&&s.charAt(i)==='Z')i++;else "
    "if(k!==21&&(prefix==='UTC'||prefix==='GMT')&&s.charAt(i+3)!=='+'&&s.charAt(i+3)!=="
    "'-')i+=3;else{ "
    " if(prefix==='GMT')i+=3;const sign=s.charAt(i);if(sign!=='+'&&sign!=='-')throw "
    "new Error('zone');i++;let h=0;for(let "
    "a=0;a<4;a++){if(a===2){if(k===21&&n===1)break;if(k===21&&n===3||prefix==='GMT'){"
    "if(s.charAt(i)!==':')throw new Error('zone');i++;}}const "
    "x=s.charCodeAt(i)-48;if(!(x>=0&&x<=9))throw new "
    "Error('zone');if(a<2)h=h*10+x;else m=m*10+x;i++;}if(h>23||m>59)throw new "
    "Error('zone');m=(h*60+m)*(sign==='-'?-1:1);} "
    " c.setTimeZone(new $SimpleZone(m*60000,'GMT'));continue; "
    " }else{ "
    " const "
    "end=j+1<this.codes.length&&this.codes[j+1]>=0?i+n:s.length;while(i<end){const "
    "x=s.charCodeAt(i)-48;if(!(x>=0&&x<=9))break;v=v*10+x;i++;}if(i===start)throw new "
    "Error('number'); "
    " if((k===1||k===19)&&n<=2&&i-start===2){const "
    "pivot=$millisInstant(this.pivot+this.cal.z.getOffset(this.pivot)).y;v+=Math.floor("
    "pivot/100)*100;if(v<pivot)v+=100;shortYear=true;} "
    " if(k===2||k===22)v--;if(k===20)v=v===7?1:v+1;if(k===4||k===15){const "
    "max=k===4?24:12;if(!c.lenient&&(v<1||v>max))throw new "
    "Error('hour');if(v===max)v=0;field=k===4?11:10;}} "
    " if(k===19)weekYear=v;else if(k===12)week=v;else if(field===7)weekday=v;else "
    "if(field===6)ordinal=v;else c.set(field,v); "
    " } "
    " if(ordinal>=0){const "
    "year=c.pending[1];if(!c.lenient&&(ordinal<1||ordinal>(c.isLeapYear(year)?366:365))"
    ")throw new Error('day of year');const day=c.start(year,0,1)+ordinal-1;const "
    "date=$millisInstant(day*86400000);c.set(date.y,date.m-1,date.d);} "
    " if(weekYear>=0||week>=0)c.setWeekDate(weekYear>=0?weekYear:c.pending[1],week<0?1:"
    "week,weekday||c.first); "
    " else if(weekday&&!c.isSet(5))c.set(7,weekday); "
    " if(shortYear&&c.getTimeInMillis()<this.pivot)c.add(1,100);const "
    "d=c.getTime();if(!c.lenient&&weekday&&c.get(7)!==weekday)throw new "
    "Error('weekday');this.cal.setTime(d);pos.i=i;return d; "
    " }catch(e){pos.error=i;if(!args.length)throw new Error('ParseException');return "
    "null;} "
    " } "
    "} ";
