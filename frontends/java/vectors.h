/* Fixed-width Vector API shapes. Each result owns a new set of lanes, and
 * indexed transfers validate all active lanes before storing any values. */
static const char *vector_call(Java *j) {
  if (j->l.token.kind != TOK_NAME ||
      (!token_is(&j->l, "jdk") && !strstr(j->l.token.text, "Vector"))) {
    return NULL;
  }
  const char *types[] = {"ByteVector",   "ShortVector", "IntVector", "FloatVector",
                         "DoubleVector", "VectorMask",  NULL};
  const int widths[] = {8, 16, 32, 32, 64, 1};
  for (int i = 0; types[i]; i++) {
    Lexer look;
    const char *owner = format(j, "jdk.incubator.vector.%s", types[i]);
    const char *member = sdk_member(j, owner, &look);
    if (!member) {
      continue;
    }
    const char *fn = NULL;
    int bits = 0;
    if (i != 5 && !strncmp(member, "SPECIES_", 8)) {
      const char *sizes[] = {"64", "128", "256", "512", NULL};
      for (int k = 0; sizes[k]; k++) {
        if (!strcmp(member + 8, sizes[k])) {
          bits = 64 << k;
        }
      }
      if (!bits) {
        return NULL;
      }
    } else if (token_is(&look, "(")) {
      if (!strcmp(member, "fromArray")) {
        fn = i == 5 ? "$maskLoad" : "$vectorLoad";
      } else if (i != 5 && !strcmp(member, "broadcast")) {
        fn = "$vectorBroadcast";
      } else if (i != 5 && !strcmp(member, "zero")) {
        fn = "$vectorZero";
      }
    }
    if (!bits && !fn) {
      return NULL;
    }
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    j->vectors = 1;
    j->numeric |= 7;
    if (bits) {
      write_word(j, format(j, "new $Species('%s',%d,%d)", types[i], widths[i], bits));
      return "VectorSpecies";
    }
    write_word(j, fn);
    arguments(j);
    return types[i];
  }
  return NULL;
}

static const char vector_support[] =
    "class $Species { "
    "t:string;w:number;bits:number;constructor(t:string,w:number,bits:number){this.t=t;"
    "this.w=w;this.bits=bits;}length():number{return "
    "this.bits/this.w;}elementSize():number{return "
    "this.w;}vectorBitSize():number{return this.bits;}vectorByteSize():number{return "
    "this.bits/8;}"
    "narrow(x:number):number{if(this.t==='FloatVector')return "
    "$javaF32(x);if(this.t==='DoubleVector')return x;if(this.w===8)return "
    "(x<<24)>>24;if(this.w===16)return (x<<16)>>16;return x|0;}"
    "same(s:$Species):boolean{return this.t===s.t&&this.bits===s.bits;}}"
    "class "
    "$LaneMask{s:$Species;a:boolean[];constructor(s:$Species,a:boolean[]){this.s=s;"
    "this.a=a;}length():number{return "
    "this.a.length;}laneIsSet(i:number):boolean{if(i<0||i>=this.length())throw new "
    "Error('IndexOutOfBoundsException');return this.a[i];}toLong():number{let "
    "n=0;for(let i=this.length()-1;i>=0;i--){n=n*2+(this.a[i]?1:0);}return "
    "n;}toArray():boolean[]{return this.a.slice();}}"
    "function "
    "$maskLoad(s:$Species,data:boolean[],off:number):$LaneMask{if(off<0||off+s.length()"
    ">data.length)throw new Error('IndexOutOfBoundsException');return new "
    "$LaneMask(s,data.slice(off,off+s.length()));}"
    "function $laneOffsets(s:$Species,n:number,off:number,p:any[]):number[]{const "
    "indexed=p.length>=2;const mask=p.length%2===1?p[p.length-1]:null;const "
    "result:number[]=[];for(let "
    "i=0;i<s.length();i++){if(mask!==null&&!mask.laneIsSet(i)){result.push(-1);"
    "continue;}if(indexed&&(p[1]+i<0||p[1]+i>=p[0].length))throw new "
    "Error('IndexOutOfBoundsException');const "
    "j=off+(indexed?p[0][p[1]+i]:i);if(j<0||j>=n)throw new "
    "Error('IndexOutOfBoundsException');result.push(j);}return result;}"
    "function $vectorLoad(s:$Species,data:number[],off:number,...p:any[]):$Lanes{const "
    "indexes=$laneOffsets(s,data.length,off,p);const a:number[]=[];for(let "
    "i=0;i<s.length();i++)a.push(indexes[i]<0?0:data[indexes[i]]);return new "
    "$Lanes(s,a);}"
    "function $vectorBroadcast(s:$Species,v:number):$Lanes{const a:number[]=[];for(let "
    "i=0;i<s.length();i++)a.push(s.narrow(v));return new $Lanes(s,a);}function "
    "$vectorZero(s:$Species):$Lanes{return $vectorBroadcast(s,0);}"
    "class $Lanes "
    "{s:$Species;a:number[];constructor(s:$Species,a:number[]){this.s=s;this.a=a;}"
    "length():number{return "
    "this.a.length;}lane(i:number):number{if(i<0||i>=this.length())throw new "
    "Error('IllegalArgumentException');return "
    "this.a[i];}withLane(i:number,v:number):$Lanes{this.lane(i);const "
    "a=this.a.slice();a[i]=this.s.narrow(v);return new $Lanes(this.s,a);}"
    "intoArray(dst:number[],off:number,...p:any[]):void{const "
    "indexes=$laneOffsets(this.s,dst.length,off,p);for(let "
    "i=0;i<this.length();i++)if(indexes[i]>=0)dst[indexes[i]]=this.a[i];}"
    "toArray():number[]{return this.a.slice();}toDoubleArray():number[]{return "
    "this.a.slice();}toIntArray():number[]{const a:number[]=[];for(let "
    "i=0;i<this.length();i++){const x=this.a[i];if($javaI32(x)!==x)throw new "
    "Error('IllegalArgumentException');a.push(x);}return a;}"
    "broadcast(v:number):$Lanes{return "
    "$vectorBroadcast(this.s,v);}value(b:any,i:number):number{if(b instanceof "
    "$Lanes){if(!this.s.same(b.s))throw new Error('ClassCastException');return "
    "b.a[i];}return b;}"
    "compute(op:string,x:number,y:number,z:number):number{if(op==='NEG')return "
    "-x;if(op==='ABS')return x===0?0:x<0?-x:x;if(op==='NOT')return "
    "~x;if(op==='ADD')return x+y;if(op==='SUB')return x-y;if(op==='MUL')return "
    "this.s.t==='IntVector'?$javaMul32(x,y):x*y;if(op==='DIV'){if(y===0&&this.s.t!=='"
    "FloatVector'&&this.s.t!=='DoubleVector')throw new "
    "Error('ArithmeticException');return x/y;}if(op==='AND')return "
    "x&y;if(op==='OR')return x|y;if(op==='XOR')return "
    "x^y;if(op==='BITWISE_BLEND')return "
    "x^((x^y)&z);if(op==='MIN'||op==='MAX'){if(x!==x||y!==y)return "
    "x+y;if(x===0&&y===0)return (op==='MIN'?1/x<1/y:1/x>1/y)?x:y;return "
    "(op==='MIN'?x<y:x>y)?x:y;}if(op==='BLEND')return y;throw new "
    "Error('UnsupportedOperationException');}"
    "applyLanes(op:string,p:any[]):$Lanes{const mask=p.length&&p[p.length-1] "
    "instanceof $LaneMask?p[p.length-1]:null;const "
    "count=p.length-(mask===null?0:1);const a=this.a.slice();for(let "
    "i=0;i<a.length;i++){if(mask!==null&&!mask.laneIsSet(i))continue;const "
    "y=count>0?this.value(p[0],i):0;const "
    "z=count>1?this.value(p[1],i):0;a[i]=this.s.narrow(this.compute(op,a[i],y,z));}"
    "return new $Lanes(this.s,a);}"
    "lanewise(op:any,...p:any[]):$Lanes{return "
    "this.applyLanes(op.name(),p);}neg():$Lanes{return "
    "this.applyLanes('NEG',[]);}abs():$Lanes{return "
    "this.applyLanes('ABS',[]);}not():$Lanes{return this.applyLanes('NOT',[]);}"
    "add(...p:any[]):$Lanes{return "
    "this.applyLanes('ADD',p);}sub(...p:any[]):$Lanes{return "
    "this.applyLanes('SUB',p);}mul(...p:any[]):$Lanes{return "
    "this.applyLanes('MUL',p);}div(...p:any[]):$Lanes{return "
    "this.applyLanes('DIV',p);}and(y:any):$Lanes{return "
    "this.applyLanes('AND',[y]);}or(y:any):$Lanes{return "
    "this.applyLanes('OR',[y]);}min(y:any):$Lanes{return "
    "this.applyLanes('MIN',[y]);}max(y:any):$Lanes{return "
    "this.applyLanes('MAX',[y]);}bitwiseBlend(y:any,z:any):$Lanes{return "
    "this.applyLanes('BITWISE_BLEND',[y,z]);}blend(y:any,m:$LaneMask):$Lanes{return "
    "this.applyLanes('BLEND',[y,m]);}"
    "addIndex(scale:number):$Lanes{const a=this.a.slice();for(let "
    "i=0;i<a.length;i++)a[i]=this.s.narrow(a[i]+i*scale);return new $Lanes(this.s,a);}"
    "predicate(op:string,b:any,p:any[]):$LaneMask{const a:boolean[]=[];for(let "
    "i=0;i<this.length();i++){const x=this.a[i];const y=this.value(b,i);let "
    "v=false;if(op==='IS_NEGATIVE')v=x<0||(x===0&&1/x<0);else "
    "if(op==='EQ')v=x===y;else if(op==='NE')v=x!==y;else if(op==='LT')v=x<y;else "
    "if(op==='LE')v=x<=y;else if(op==='GT')v=x>y;else if(op==='GE')v=x>=y;else throw "
    "new "
    "Error('UnsupportedOperationException');a.push(v&&(!p.length||p[0].laneIsSet(i)));}"
    "return new $LaneMask(this.s,a);}"
    "compare(op:any,b:any,...p:any[]):$LaneMask{return "
    "this.predicate(op.name(),b,p);}test(op:any,...p:any[]):$LaneMask{return "
    "this.predicate(op.name(),0,p);}eq(b:any):$LaneMask{return "
    "this.predicate('EQ',b,[]);}lt(b:any):$LaneMask{return this.predicate('LT',b,[]);}"
    "reduce(op:any,p:any[]):number{const "
    "name=op.name();if(name!=='ADD'&&name!=='MUL'&&name!=='OR'&&name!=='XOR'&&name!=='"
    "AND')throw new Error('UnsupportedOperationException');let "
    "v=name==='MUL'?1:name==='AND'?-1:0;for(let "
    "i=0;i<this.length();i++)if(!p.length||p[0].laneIsSet(i))v=this.s.narrow(this."
    "compute(name,v,this.a[i],0));return "
    "v;}reduceLanes(op:any,...p:any[]):number{return "
    "this.reduce(op,p);}reduceLanesToLong(op:any,...p:any[]):number{const "
    "x=this.reduce(op,p);if(x%1!==0)throw new Error('IllegalArgumentException');return "
    "x;}"
    "compress(m:$LaneMask):$Lanes{const out=$vectorZero(this.s);let k=0;for(let "
    "i=0;i<this.length();i++)if(m.laneIsSet(i))out.a[k++]=this.a[i];return "
    "out;}expand(m:$LaneMask):$Lanes{const out=$vectorZero(this.s);let k=0;for(let "
    "i=0;i<this.length();i++)if(m.laneIsSet(i))out.a[i]=this.a[k++];return out;}"
    "slice(origin:number,...p:any[]):$Lanes{const "
    "n=this.length();if(origin<0||origin>n)throw new "
    "Error('IndexOutOfBoundsException');const a:number[]=[];for(let i=0;i<n;i++){const "
    "j=i+origin;a.push(p.length>1&&!p[1].laneIsSet(i)?0:j<n?this.a[j]:p.length?p[0]."
    "lane(j-n):0);}return new $Lanes(this.s,a);}"
    "unslice(origin:number,...p:any[]):$Lanes{const n=this.length();const "
    "part=p.length?p[1]:0;if(origin<0||origin>n||part<0||part>1)throw new "
    "Error('IndexOutOfBoundsException');const "
    "out=p.length?p[0].toArray():$vectorZero(this.s).a;for(let i=0;i<n;i++){const "
    "j=origin+i-part*n;if(j>=0&&j<n&&(p.length<3||p[2].laneIsSet(i)))out[j]=this.a[i];}"
    "return new $Lanes(this.s,out);}"
    "equals(b:any):boolean{if(!(b instanceof $Lanes)||!this.s.same(b.s))return "
    "false;for(let i=0;i<this.length();i++){const x=this.a[i];const "
    "y=b.a[i];if(x===y){if(x===0&&1/x!==1/y)return false;}else if(x===x||y===y)return "
    "false;}return true;}toString():string{return '['+this.a.join(', ')+']';}} ";
