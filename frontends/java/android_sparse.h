/* Only the primitive sparse arrays have eager deletion and value lookup by
 * primitive equality. SparseArray<E> has a separate, lazy deletion contract. */
typedef struct {
  const char *name, *type, *value;
  unsigned flag;
} SparseArrayType;

static const SparseArrayType sparse_arrays[] = {
    {"SparseIntArray", "$SparseIntArray", "int", 1},
    {"SparseLongArray", "$SparseLongArray", "long", 2},
    {"SparseBooleanArray", "$SparseBooleanArray", "boolean", 4},
};

static const SparseArrayType *sparse_array(Java *j, const char *owner) {
  if (!owner || java_profile() == JAVA_JDK) {
    return NULL;
  }
  Name *declared = lookup(j->declared_types, owner);
  if (declared) {
    owner = declared->type;
    if (!owner) {
      return NULL;
    }
  }
  if (!strncmp(owner, "android.util.", 13)) {
    owner += 13;
  } else if (declared || !lookup(j->imports, "android.util")) {
    return NULL;
  }
  for (size_t i = 0; i < sizeof sparse_arrays / sizeof *sparse_arrays; i++) {
    if (!strcmp(owner, sparse_arrays[i].name)) {
      return &sparse_arrays[i];
    }
  }
  return NULL;
}

static const char *sparse_member(Java *j, const SparseArrayType *array,
                                 const char *owner, const char *name) {
  static const struct {
    const char *name, *result;
    int arity;
  } methods[] = {
      {"get", NULL, 1},         {"put", "void", 2},         {"append", "void", 2},
      {"delete", "void", 1},    {"clear", "void", 0},       {"size", "int", 0},
      {"keyAt", "int", 1},      {"valueAt", NULL, 1},       {"removeAt", "void", 1},
      {"indexOfKey", "int", 1}, {"indexOfValue", "int", 1}, {"setValueAt", "void", 2},
      {"clone", "self", 0},     {"toString", "String", 0}};

  for (size_t i = 0; i < sizeof methods / sizeof *methods; i++) {
    if (strcmp(name, methods[i].name)) {
      continue;
    }
    if (!strcmp(name, "setValueAt") && !strcmp(array->value, "long")) {
      error(j, "SparseLongArray.setValueAt is hidden from SDK callers");
    }
    write_word(j, format(j, ".%s", name));
    int count = argument_list(j, NULL);
    if (count != methods[i].arity && (strcmp(name, "get") || count != 2)) {
      error(j, "invalid sparse array method arguments");
    }
    const char *result = methods[i].result;
    return !result ? array->value : !strcmp(result, "self") ? owner : result;
  }
  /* Object methods, including identity equality for int and long arrays,
   * follow the usual Java dispatch rules. */
  return NULL;
}

/* Maintain parallel arrays in signed key order. An unsuccessful lookup returns
 * the complemented insertion position, including before or after all keys. */
static const char sparse_support[] =
    "class %s {private keys:number[]=[];private vals:%s[]=[];"
    "constructor(capacity:number=0){if(capacity<0)throw new "
    "Error('NegativeArraySizeException');}"
    "size():number{return this.keys.length;}"
    "clear(){this.keys=[];this.vals=[];}"
    "indexOfKey(key:number):number{let low=0;let high=this.keys.length;"
    "while(low<high){const mid=(low+high)>>>1;const k=this.keys[mid];"
    "if(k<key)low=mid+1;else if(k>key)high=mid;else return mid;}return ~low;}"
    "indexOfValue(v:%s):number{for(let i=0;i<this.vals.length;i++)"
    "if(this.vals[i]===v)return i;return -1;}"
    "get(key:number,missing:%s=%s):%s{const i=this.indexOfKey(key);"
    "return i<0?missing:this.vals[i];}"
    "put(key:number,v:%s){const i=this.indexOfKey(key);if(i>=0)this.vals[i]=v;"
    "else{this.keys.splice(~i,0,key);this.vals.splice(~i,0,v);}}"
    "append(key:number,v:%s){const n=this.keys.length;"
    "if(n>0&&key<=this.keys[n-1])this.put(key,v);"
    "else{this.keys.push(key);this.vals.push(v);}}"
    "private $check(i:number){if(i<0||i>=this.keys.length)throw new "
    "Error('ArrayIndexOutOfBoundsException');}"
    "keyAt(i:number):number{this.$check(i);return this.keys[i];}"
    "valueAt(i:number):%s{this.$check(i);return this.vals[i];}"
    "removeAt(i:number){this.$check(i);this.keys.splice(i,1);this.vals.splice(i,1);}"
    "delete(key:number){const i=this.indexOfKey(key);if(i>=0)this.removeAt(i);}"
    "clone():%s{const copy=new "
    "%s();copy.keys=this.keys.slice();copy.vals=this.vals.slice();return copy;}"
    "toString():string{let s='{';for(let i=0;i<this.keys.length;i++){"
    "if(i>0)s+=', ';s+=this.keys[i]+'='+this.vals[i];}return s+'}';}%s%s}";

static const char sparse_boolean_support[] =
    "equals(other:any):boolean{if(!(other instanceof $SparseBooleanArray)||"
    "this.keys.length!==other.keys.length)return false;"
    "for(let i=0;i<this.keys.length;i++)if(this.keys[i]!==other.keys[i]||"
    "this.vals[i]!==other.vals[i])return false;return true;}"
    "hashCode():number{let h=this.keys.length;for(let i=0;i<this.keys.length;i++)"
    "h=(31*h+this.keys[i])|(this.vals[i]?1:0);return h;}";

static void emit_sparse_arrays(Java *j) {
  for (size_t i = 0; i < sizeof sparse_arrays / sizeof *sparse_arrays; i++) {
    const SparseArrayType *array = &sparse_arrays[i];
    if (!(j->sparse & array->flag)) {
      continue;
    }
    int boolean = !strcmp(array->value, "boolean");
    const char *v = boolean ? "boolean" : "number";
    const char *setter =
        !strcmp(array->value, "long")
            ? ""
            : format(j, "setValueAt(i:number,v:%s){this.$check(i);this.vals[i]=v;}", v);
    wrap(j, 0,
         format(j, sparse_support, array->type, v, v, v, boolean ? "false" : "0", v, v,
                v, v, array->type, array->type, setter,
                boolean ? sparse_boolean_support : ""),
         "");
  }
}
