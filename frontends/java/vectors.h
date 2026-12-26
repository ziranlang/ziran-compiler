/* Fixed-width Vector API shapes. Each result owns a new set of lanes, and
 * indexed transfers validate all active lanes before storing any values. */
static const char *vector_call(Java *j) {
  if (j->l.token.kind != TOK_NAME ||
      (!token_is(&j->l, "jdk") && !strstr(j->l.token.text, "Vector"))) {
    return NULL;
  }
  const char *types[] = {"ByteVector",  "ShortVector",   "IntVector",
                         "FloatVector", "DoubleVector",  "LongVector",
                         "VectorMask",  "VectorShuffle", NULL};
  const int widths[] = {8, 16, 32, 32, 64, 64, 1};
  for (int i = 0; types[i]; i++) {
    Lexer look;
    const char *owner = format(j, "jdk.incubator.vector.%s", types[i]);
    const char *member = sdk_member(j, owner, &look);
    if (!member) {
      continue;
    }
    const char *fn = NULL;
    int bits = 0;
    if (i < 6 && !strncmp(member, "SPECIES_", 8)) {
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
        fn = i == 6 ? "$maskLoad" : i == 7 ? "$shuffleLoad" : "$vectorLoad";
      } else if (i >= 6 && !strcmp(member, "fromValues")) {
        fn = i == 6 ? "$maskValues" : "$shuffleValues";
      } else if (i == 6 && !strcmp(member, "fromLong")) {
        fn = "$maskBits";
      } else if (i == 7 && !strcmp(member, "iota")) {
        fn = "$shuffleIota";
      } else if (i == 7 && !strcmp(member, "makeZip")) {
        fn = "$zipLanes";
      } else if (i == 7 && !strcmp(member, "makeUnzip")) {
        fn = "$unzipLanes";
      } else if (i < 6 && !strcmp(member, "broadcast")) {
        fn = "$vectorBroadcast";
      } else if (i < 6 && !strcmp(member, "zero")) {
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
    return i < 6 ? "$Lanes" : types[i];
  }
  return NULL;
}

static const char vector_support[] =
    "function $vectorPrint(x:any):any{return x instanceof $Species||x instanceof "
    "$LaneMask||x instanceof $LaneShuffle||x instanceof $Lanes?x.toString():x;} "
    "class $Species { "
    "t:string;w:number;bits:number;constructor(t:string,w:number,bits:number){this.t=t;"
    "this.w=w;this.bits=bits;}length():number{return "
    "this.bits/this.w;}elementSize():number{return "
    "this.w;}vectorBitSize():number{return this.bits;}vectorByteSize():number{return "
    "this.bits/8;}"
    "narrow(x:number):number{if(this.t==='FloatVector')return "
    "$javaF32(x);if(this.t==='DoubleVector')return "
    "x;if(this.t==='LongVector'){if(!Number.isSafeInteger(x))throw new Error('long "
    "outside exact numeric range');return x===0?0:x;}if(this.w===8)return "
    "(x<<24)>>24;if(this.w===16)return (x<<16)>>16;return x|0;}"
    "equals(b:any):boolean{return b instanceof $Species&&this.same(b);} "
    "toString():string{return "
    "'Species['+this.t.substring(0,this.t.length-6).toLowerCase()+', "
    "'+this.length()+', S_'+this.bits+'_BIT]';} "
    "checkValue(x:number):number{if(this.narrow(x)!==x)throw new "
    "Error('IllegalArgumentException');return x;} "
    "broadcast(x:number):$Lanes{return "
    "$vectorBroadcast(this,this.checkValue(x));}zero():$Lanes{return "
    "$vectorZero(this);} "
    "fromArray(a:number[],off:number):$Lanes{return "
    "$vectorLoad(this,a,off);}loadMask(a:boolean[],off:number):$LaneMask{return "
    "$maskLoad(this,a,off);} "
    "maskAll(b:boolean):$LaneMask{return "
    "$maskBits(this,b?-1:0);}loopBound(n:number):number{return "
    "n-Math.floor((n%this.length()+this.length())%this.length());} "
    "indexInRange(off:number,limit:number):$LaneMask{return "
    "this.maskAll(true).indexInRange(off,limit);} "
    "shuffleFromArray(a:number[],off:number):$LaneShuffle{return "
    "$shuffleLoad(this,a,off);}shuffleFromValues(a:number[]):$LaneShuffle{return "
    "$shuffleValues(this,a);} "
    "iotaShuffle(start:number,step:number,wrap:boolean):$LaneShuffle{return "
    "$shuffleIota(this,start,step,wrap);} "
    "same(s:$Species):boolean{return this.t===s.t&&this.bits===s.bits;}}"
    "class "
    "$LaneMask{s:$Species;a:boolean[];constructor(s:$Species,a:boolean[]){this.s=s;"
    "this.a=a;}length():number{return "
    "this.a.length;}laneIsSet(i:number):boolean{if(i<0||i>=this.length())throw new "
    "Error('IndexOutOfBoundsException');return this.a[i];}toLong():number{let "
    "n=0;for(let i=this.length()-1;i>=0;i--){n=n*2+(this.a[i]?1:0);}return "
    "n;}toArray():boolean[]{return this.a.slice();}"
    "vectorSpecies():$Species{return "
    "this.s;}check(s:$Species):$LaneMask{if(!this.s.same(s))throw new "
    "Error('ClassCastException');return this;} "
    "cast(s:$Species):$LaneMask{if(this.length()!==s.length())throw new "
    "Error('IllegalArgumentException');return new $LaneMask(s,this.a.slice());} "
    "trueCount():number{let n=0;for(let "
    "i=0;i<this.length();i++)if(this.a[i])n++;return n;}allTrue():boolean{return "
    "this.trueCount()===this.length();}anyTrue():boolean{return "
    "this.firstTrue()<this.length();} "
    "firstTrue():number{for(let i=0;i<this.length();i++)if(this.a[i])return i;return "
    "this.length();}lastTrue():number{for(let "
    "i=this.length()-1;i>=0;i--)if(this.a[i])return i;return -1;} "
    "compress():$LaneMask{return this.s.indexInRange(0,this.trueCount());} "
    "indexInRange(off:number,limit:number):$LaneMask{const a=this.a.slice();for(let "
    "i=0;i<a.length;i++)a[i]=a[i]&&off+i>=0&&off+i<limit;return new "
    "$LaneMask(this.s,a);} "
    "combine(b:$LaneMask,op:string):$LaneMask{b.check(this.s);const "
    "a=this.a.slice();for(let i=0;i<a.length;i++){const "
    "x=a[i],y=b.a[i];a[i]=op==='and'?x&&y:op==='or'?x||y:op==='xor'?x!==y:op==='eq'?x=="
    "=y:x&&!y;}return new $LaneMask(this.s,a);} "
    "and(b:$LaneMask):$LaneMask{return "
    "this.combine(b,'and');}or(b:$LaneMask):$LaneMask{return "
    "this.combine(b,'or');}xor(b:$LaneMask):$LaneMask{return "
    "this.combine(b,'xor');}eq(b:$LaneMask):$LaneMask{return "
    "this.combine(b,'eq');}andNot(b:$LaneMask):$LaneMask{return "
    "this.combine(b,'andNot');}not():$LaneMask{return this.xor(this.s.maskAll(true));} "
    "equals(b:any):boolean{return b instanceof "
    "$LaneMask&&this.s.same(b.s)&&this.eq(b).allTrue();} "
    "toVector():$Lanes{const a=$vectorZero(this.s);for(let "
    "i=0;i<this.length();i++)if(this.a[i])a.a[i]=-1;return a;} "
    "intoArray(a:boolean[],off:number):void{if(off<0||off+this.length()>a.length)throw "
    "new Error('IndexOutOfBoundsException');for(let "
    "i=0;i<this.length();i++)a[off+i]=this.a[i];} "
    "toString():string{let r='Mask[';for(let "
    "i=0;i<this.length();i++)r+=this.a[i]?'T':'.';return r+']';} "
    "}"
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
    "function $maskBits(s:$Species,x:number):$LaneMask{const a:boolean[]=[];for(let "
    "i=0;i<s.length();i++){a.push(x%2!==0);x=Math.floor(x/2);}return new "
    "$LaneMask(s,a);} "
    "function "
    "$maskValues(s:$Species,a:boolean[]):$LaneMask{if(a.length!==s.length())throw new "
    "Error('IllegalArgumentException');return $maskLoad(s,a,0);} "
    "function "
    "$shuffleLoad(s:$Species,a:number[],off:number):$LaneShuffle{if(off<0||off+s."
    "length()>a.length)throw new Error('IndexOutOfBoundsException');return new "
    "$LaneShuffle(s,a.slice(off,off+s.length()));} "
    "function "
    "$shuffleValues(s:$Species,a:number[]):$LaneShuffle{if(a.length!==s.length())throw "
    "new Error('IllegalArgumentException');return $shuffleLoad(s,a,0);} "
    "function "
    "$shuffleIota(s:$Species,start:number,step:number,wrap:boolean):$LaneShuffle{const "
    "a:number[]=[];for(let i=0;i<s.length();i++){const "
    "x=(start+i*step)|0;a.push(wrap?x&(s.length()-1):x);}return new "
    "$LaneShuffle(s,a);} "
    "function "
    "$shuffleZip(s:$Species,part:number,unzip:boolean):$LaneShuffle{if(part!==0&&part!="
    "=1)throw new Error('IndexOutOfBoundsException');const a:number[]=[];for(let "
    "i=0;i<s.length();i++){const "
    "j=i+part*s.length();a.push(unzip?i*2+part:(j>>1)+(j%2)*s.length());}return new "
    "$LaneShuffle(s,a);} "
    "function $zipLanes(s:$Species,p:number):$LaneShuffle{return "
    "$shuffleZip(s,p,false);}function "
    "$unzipLanes(s:$Species,p:number):$LaneShuffle{return $shuffleZip(s,p,true);} "
    "class "
    "$LaneShuffle{s:$Species;a:number[];constructor(s:$Species,a:number[]){this.s=s;"
    "this.a=a;for(let "
    "i=0;i<a.length;i++)if(a[i]<0||a[i]>=a.length)a[i]=this.wrapIndex(a[i])-a.length;} "
    "length():number{return this.a.length;}vectorSpecies():$Species{return "
    "this.s;}check(s:$Species):$LaneShuffle{if(!this.s.same(s))throw new "
    "Error('ClassCastException');return this;} "
    "cast(s:$Species):$LaneShuffle{if(s.length()!==this.length())throw new "
    "Error('IllegalArgumentException');return new $LaneShuffle(s,this.a.slice());} "
    "wrapIndex(i:number):number{return "
    "i&(this.length()-1);}checkIndex(i:number):number{if(i<0||i>=this.length())throw "
    "new Error('IndexOutOfBoundsException');return i;} "
    "checkIndexes():$LaneShuffle{for(let "
    "i=0;i<this.length();i++)this.checkIndex(this.a[i]);return "
    "this;}wrapIndexes():$LaneShuffle{const a=this.a.slice();for(let "
    "i=0;i<a.length;i++)a[i]=this.wrapIndex(a[i]);return new $LaneShuffle(this.s,a);} "
    "laneSource(i:number):number{return "
    "this.a[this.checkIndex(i)];}laneIsValid():$LaneMask{const a:boolean[]=[];for(let "
    "i=0;i<this.length();i++)a.push(this.a[i]>=0);return new $LaneMask(this.s,a);} "
    "rearrange(q:$LaneShuffle):$LaneShuffle{q.check(this.s);const "
    "a:number[]=[];for(let "
    "i=0;i<this.length();i++)a.push(this.laneSource(q.a[i]));return new "
    "$LaneShuffle(this.s,a);} "
    "intoArray(a:number[],off:number):void{if(off<0||off+this.length()>a.length)throw "
    "new Error('IndexOutOfBoundsException');for(let "
    "i=0;i<this.length();i++)a[off+i]=this.a[i];} "
    "toArray():number[]{return this.a.slice();}toVector():$Lanes{return new "
    "$Lanes(this.s,this.toArray());}toString():string{return 'Shuffle['+this.a.join(', "
    "')+']';} "
    "equals(b:any):boolean{if(!(b instanceof $LaneShuffle)||!this.s.same(b.s))return "
    "false;for(let i=0;i<this.length();i++)if(this.a[i]!==b.a[i])return false;return "
    "true;}} "
    "class $Lanes "
    "{s:$Species;a:number[];constructor(s:$Species,a:number[]){this.s=s;this.a=a;}"
    "length():number{return "
    "this.a.length;}lane(i:number):number{if(i<0||i>=this.length())throw new "
    "Error('IllegalArgumentException');return "
    "this.a[i];}withLane(i:number,v:number):$Lanes{this.lane(i);const "
    "a=this.a.slice();a[i]=this.s.narrow(v);return new $Lanes(this.s,a);}"
    "species():$Species{return this.s;}bitSize():number{return "
    "this.s.bits;}byteSize():number{return "
    "this.s.vectorByteSize();}elementSize():number{return this.s.w;} "
    "check(s:$Species):$Lanes{if(!this.s.same(s))throw new "
    "Error('ClassCastException');return this;}maskAll(b:boolean):$LaneMask{return "
    "this.s.maskAll(b);} "
    "toLongArray():number[]{for(let "
    "i=0;i<this.length();i++)if(!Number.isSafeInteger(this.a[i]))throw new "
    "Error('IllegalArgumentException');return this.a.slice();} "
    "toShuffle():$LaneShuffle{const a:number[]=[];for(let "
    "i=0;i<this.length();i++)a.push($javaI32(this.a[i]));return new "
    "$LaneShuffle(this.s,a);} "
    "rearrange(q:$LaneShuffle,...p:any[]):$Lanes{q.check(this.s);const "
    "second=p.length?p[0].check(this.s):null;const a:number[]=[];for(let "
    "i=0;i<this.length();i++){const j=q.a[i];if(second instanceof "
    "$LaneMask&&!second.laneIsSet(i))a.push(0);else if(j<0&&second instanceof "
    "$Lanes)a.push(second.lane(j+this.length()));else "
    "a.push(this.a[q.checkIndex(j)]);}return new $Lanes(this.s,a);} "
    "selectFrom(b:$Lanes,...p:any[]):$Lanes{return "
    "p.length?b.rearrange(this.toShuffle(),p[0]):b.rearrange(this.toShuffle());} "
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
    /* Split exact long operands into signed high and unsigned low parts, so
     * JS bit operators never discard the upper bits of a lane. */
    "bits(op:string,x:number,y:number,z:number):number{if(op==='AND')return "
    "x&y;if(op==='OR')return x|y;if(op==='XOR')return x^y;return x^((x^y)&z);} "
    "compute(op:string,x:number,y:number,z:number):number{if(this.s.t==='LongVector'){"
    "if(op==='NOT')return "
    "-1-x;if(op==='AND'||op==='OR'||op==='XOR'||op==='BITWISE_BLEND'){const "
    "base=67108864;const "
    "upper=this.bits(op,Math.floor(x/base),Math.floor(y/base),Math.floor(z/"
    "base));return upper*base+(this.bits(op,x,y,z)&67108863);}}if(op==='NEG')return "
    "-x;if(op==='ABS')return x===0?0:x<0?-x:x;if(op==='NOT')return "
    "~x;if(op==='ADD')return x+y;if(op==='SUB')return x-y;if(op==='MUL')return "
    "this.s.t==='IntVector'?$javaMul32(x,y):x*y;if(op==='DIV'){if(y===0&&this.s.t!=='"
    "FloatVector'&&this.s.t!=='DoubleVector')throw new "
    "Error('ArithmeticException');const q=x/y;return "
    "this.s.t==='LongVector'?q-q%1:q;}if(op==='AND')return "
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
    "v=false;if(op==='IS_DEFAULT')v=x===0&&1/x>0;else "
    "if(op==='IS_NEGATIVE')v=x<0||(x===0&&1/x<0);else "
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
    "false;}return true;}toString():string{const "
    "decimal=this.s.t==='DoubleVector'||this.s.t==='FloatVector';return "
    "'['+(decimal?this.a.map((x:number)=>$builderDecimal(x)):this.a).join(', "
    "')+']';}} ";
