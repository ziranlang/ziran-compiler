/* Kotlin == consults the left operand's equality implementation. A set is
 * unordered even though its iteration order is observable. Plain arrays
 * retain reference equality. Never dispatch === through this helper. */
static const char equality_support[] =
    "function $kCompare(previous:any,selectors:any[],direction:number):any{"
    "return (a:any,b:any)=>{if(previous){const result=previous(a,b);if(result)return "
    "result;}"
    "for(const select of selectors){const "
    "left=select(a),right=select(b);if(left===right)continue;"
    "if(left===null)return -direction;if(right===null)return direction;"
    "if(left<right)return -direction;if(left>right)return direction;}return 0;};}\n"
    "class $KReversed{xs:any;constructor(xs:any){this.xs=xs;}"
    "get length():number{return this.xs.length;}"
    "*[Symbol.iterator]():Generator<any,any,any>{for(let "
    "i=this.xs.length-1;i>=0;i--)yield this.xs[i];}}\n"
    "function $kList(xs:any):any{xs.$kotlinList=true;return xs;}\n"
    "function $kMapReceiver(xs:any):any{return typeof xs==='string'?xs.split(''):xs;}\n"
    "function $mappedList<T>(result:T):T{const "
    "value:any=result;if(Array.isArray(value))$kList(value);return result;}\n"
    "function $kEquals(a:any,b:any):boolean{"
    "if(a===b)return true;"
    "if(a===null||b===null||typeof a!=='object'||typeof b!=='object')return false;";
static const char equality_arrays[] =
    "if(Array.isArray(a)){"
    "if(a.$kotlinList===true){"
    "if(!Array.isArray(b)||b.$kotlinList!==true||a.length!==b.length)return false;"
    "for(let i=0;i<a.length;i++)if(!$kEquals(a[i],b[i]))return false;return true;}"
    "if(a.$kotlinSet!==true||!Array.isArray(b)||b.$kotlinSet!==true||"
    "a.length!==b.length)return false;"
    "for(const x of a)if(!$kContains(b,x))return false;return true;}"
    "return typeof a.$kotlinEquals==='function'&&a.$kotlinEquals(b);}\n"
    "function $kContains(xs:any,item:any):boolean{"
    "if(item===null||typeof item!=='object'||!Array.isArray(xs))"
    "return xs.includes(item);"
    "for(const x of xs)if($kEquals(item,x))return true;return false;}\n"
    "function $kSet(xs:any):any{const out:any=[];out.$kotlinSet=true;"
    "const seen=new Set<any>();for(const x of xs){"
    "if(x!==null&&typeof x==='object'){if($kContains(out,x))continue;}"
    "else{if(seen.has(x))continue;seen.add(x);}out.push(x);}return out;}\n";
