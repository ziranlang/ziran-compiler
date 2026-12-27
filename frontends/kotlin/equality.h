/* Kotlin == consults the left operand's equality implementation. A set is
 * unordered even though its iteration order is observable. Plain arrays
 * retain reference equality. Never dispatch === through this helper. */
static const char equality_support[] =
    "function $kList(xs:any):any{xs.$kotlinList=true;return xs;}\n"
    "function $kEquals(a:any,b:any):boolean{"
    "if(a===b)return true;"
    "if(a===null||b===null||typeof a!=='object'||typeof b!=='object')return false;"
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
