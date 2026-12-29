/* A slice header is immutable. Multiple headers can address the same storage.
 * Maps store keys separately so numeric and string keys retain their types. */
static void collection_helpers(Parser *p) {
  emit(p,
       "function $nil(s:any):any{s.nilFlag=true;return s;}"
       "function "
       "$clear(s:any):void{if(s.dict){s.keysList.splice(0,s.length);s.data.splice(0,s."
       "length);s.length=0;}else{for(let i=0;i<s.length;i++)s.data[s.start+i]=s.zero;}}"
       "function $range(s:any):any{if(s.dict)return "
       "{dict:true,keysList:s.keysList.slice(0),length:s.length};return s;}");
  emit(
      p,
      "function $view(data:any,start:number,n:number,c:number,z:any):any{return "
      "{data:data,start:start,length:n,capacity:c,zero:z,dict:false};}"
      "function "
      "$array(a:any,n:any,c:any,z:any):any{if(n===null)n=a.length;if(c===null)c=n;if("
      "n<a.length||c<n)throw 'invalid slice size';while(a.length<c)a.push(z);return "
      "$view(a,0,n,c,z);}"
      "function "
      "$part(s:any,l:number,h:any,c:any):any{if(h===null)h=s.length;if(typeof "
      "s==='string'){if(l<0||l>h||h>s.length)throw 'slice bounds';return "
      "s.slice(l,h);}if(s.nilFlag&&l===0&&h===0&&c===null)return s;if(c===null)c=s."
      "capacity;if(l<0||h<l||c<h||c>s.capacity)throw 'slice bounds';return "
      "$view(s.data,s.start+l,h-l,c-l,s.zero);}"
      "function $values(s:any):any[]{return s.data.slice(s.start,s.start+s.length);}"
      "function $extend(s:any,a:any[]):any{if(!a.length)return s;let "
      "n=s.length+a.length;let "
      "t=s;if(n>s.capacity){t=$array($values(s),n,Math.max(n,s.capacity*2),s.zero);}"
      "for(let i=0;i<a.length;i++)t.data[t.start+s.length+i]=a[i];return "
      "$view(t.data,t.start,n,t.capacity,t.zero);}"
      "function $copy(d:any,s:any):number{const a=$values(s);const "
      "n=Math.min(d.length,s.length);for(let i=0;i<n;i++)d.data[d.start+i]=a[i];return "
      "n;}"
      "function $dict(a:any[],z:any,hint:number):any{const keys:any[]=[];const "
      "data:any[]=[];for(let "
      "i=0;i<a.length;i+=2){keys.push(a[i]);data.push(a[i+1]);}return "
      "{keysList:keys,data:data,dict:true,length:keys.length,zero:z};}"
      "function $key(s:any,i:number):any{if(s.iterator)return "
      "s.pair?s.key(i):s.value(i);return s.dict?s.keysList[i]:i;}"
      "function $read(s:any,k:any):any{if(s.dict){const i=s.keysList.indexOf(k);return "
      "i<0?s.zero:s.data[i];}if(k<0||k>=s.length)throw 'index out of range';if(typeof "
      "s==='string')return s.charCodeAt(k);return s.data[s.start+k];}"
      "function $lookup(s:any,k:any):any{return [$read(s,k),s.keysList.indexOf(k)>=0];}"
      "function $store(s:any,k:any,v:any):void{if(s.nilFlag)throw 'assignment to nil "
      "map';if(s.dict){const "
      "i=s.keysList.indexOf(k);if(i<0){s.keysList.push(k);s.data.push(v);s.length++;}"
      "else{s.data[i]=v;}return;}if(k<0||k>=s.length)throw 'index out of "
      "range';s.data[s.start+k]=v;}"
      "function $remove(s:any,k:any):void{const "
      "i=s.keysList.indexOf(k);if(i>=0){s.keysList.splice(i,1);s.data.splice(i,1);s."
      "length--;}}\n");
}

static Text zero_value(Parser *p, Text kind) {
  if (same(kind, "number")) {
    return "0";
  }
  if (same(kind, "string")) {
    return "\"\"";
  }
  if (same(kind, "boolean")) {
    return "false";
  }
  fail(p, "unsupported element zero value");
}

static Text map_zero(Parser *p) {
  need(p, "map");
  need(p, "[");
  type(p);
  need(p, "]");
  return zero_value(p, type(p));
}

static Text make_collection(Parser *p) {
  p->collections = 1;
  if (at(p, "map")) {
    Text z = map_zero(p);
    Text hint = take(p, ",") ? expression(p, 1) : "0";
    need(p, ")");
    return format(p, "$dict([],%s,%s)", z, hint);
  }
  need(p, "[");
  need(p, "]");
  Text elem = p->tok->text;
  int record =
      p->frames && same(p->tok->next->text, ".") &&
      word(p->tok->next->next->text, "StackRecord BlockProfileRecord MemProfileRecord");
  Text kind = type(p);
  Text z = record ? "$record([])" : zero_value(p, kind);
  if (record) {
    p->profile_records = 1;
  }
  need(p, ",");
  Text n = expression(p, 1);
  Text c = take(p, ",") ? expression(p, 1) : "null";
  need(p, ")");
  Text value = format(p, "$array([],%s,%s,%s)", n, c, z);
  if (p->frames && !record) {
    unsigned width = word(elem, "byte bool") ? 1
                     : same(elem, "rune")    ? 4
                     : same(elem, "string")  ? 16
                                             : 8;
    return format(p, "$trackSlice(%s,%u)", value, width);
  }
  return value;
}

static Text append_call(Parser *p) {
  p->collections = 1;
  need(p, "(");
  Text dst = expression(p, 1), args = "";
  while (take(p, ",") && !at(p, ")")) {
    Text v = expression(p, 1);
    if (take(p, "...")) {
      if (*args) {
        fail(p, "cannot mix values and slice expansion");
      }
      take(p, ",");
      need(p, ")");
      return format(p, "$extend(%s,$values(%s))", dst, v);
    }
    args = format(p, "%s%s%s", args, *args ? "," : "", v);
  }
  need(p, ")");
  return format(p, "$extend(%s,[%s])", dst, args);
}
