/* FieldPacker packs the Java components, including all three elements of a
 * three-lane vector without an extra fourth lane. Native BaseObj IDs require
 * a RenderScript context and pointer size and are intentionally excluded. */
static int rs_packer(Java *j, const char *name) {
  if (!name || java_profile() == JAVA_JDK) {
    return 0;
  }
  if (!strcmp(name, "FieldPacker")) {
    Name *type = lookup(j->declared_types, name);
    if (!type) {
      return lookup(j->imports, "android.renderscript") != NULL;
    }
    name = type->type;
  }
  return name && !strcmp(name, "android.renderscript.FieldPacker");
}

static const char *rs_packer_type(Java *j) {
  j->rs_packer = j->throwables = 1;
  return "$RsPacker";
}

static void rs_packer_constructor(Java *j, Lexer look) {
  while (j->l.token.start < look.token.start) {
    next(j);
  }
  expect(j, "(");
  write_word(j, format(j, "new %s(", rs_packer_type(j)));
  int null = token_is(&j->l, "null");
  const char *type = operation(j, 2);
  if (!null && !integral(type) && strcmp(type, "byte[]")) {
    error(j, "expected FieldPacker length or byte array");
  }
  expect(j, ")");
  write_word(j, ")");
}

typedef struct {
  const char *suffix, *element, *vector;
  int bytes, mode;
} RsPackedType;

/* Mode 0 = signed, 1 = unsigned (wider Java argument), 2 = floating. */
static const RsPackedType rs_packed_types[] = {
    {"I8", "byte", "Byte", 1, 0},    {"I16", "short", "Short", 2, 0},
    {"I32", "int", "Int", 4, 0},     {"I64", "long", "Long", 8, 0},
    {"F32", "float", "Float", 4, 2}, {"F64", "double", "Double", 8, 2},
    {"U8", "short", "Short", 1, 1},  {"U16", "int", "Int", 2, 1},
    {"U32", "long", "Long", 4, 1},   {"U64", "long", "Long", 8, 1}};

static int rs_packer_exception(Java *j, const char *name) {
  if (java_profile() == JAVA_JDK) {
    return 0;
  }
  if (!strchr(name, '.')) {
    Name *type = lookup(j->declared_types, name);
    if (type) {
      name = type->type;
    } else if (lookup(j->imports, "android.renderscript")) {
      name = format(j, "%s%s", rs_package, name);
    }
  }
  return name && (!strcmp(name, "android.renderscript.RSIllegalArgumentException") ||
                  !strcmp(name, "android.renderscript.RSRuntimeException"));
}

static int rs_packer_widens(const char *type, const char *target) {
  if (!strcmp(type, "char")) {
    type = "int";
  }
  static const char *types[] = {"byte", "short", "int", "long", "float", "double"};
  for (size_t i = 0; i < sizeof types / sizeof *types; i++) {
    if (!strcmp(types[i], type)) {
      return 1;
    }
    if (!strcmp(types[i], target)) {
      return 0;
    }
  }
  return 0;
}

static const char *rs_packer_member(Java *j, const char *name) {
  if (!strcmp(name, "reset") || !strcmp(name, "align") || !strcmp(name, "subalign") ||
      !strcmp(name, "skip")) {
    write_word(j, format(j, "!.%s(", name));
    expect(j, "(");
    if (strcmp(name, "reset") || !token_is(&j->l, ")")) {
      if (!integral(operation(j, 2))) {
        error(j, "expected integer FieldPacker argument");
      }
    }
    expect(j, ")");
    write_word(j, ")");
    return "void";
  }
  if (!strcmp(name, "getData") || !strcmp(name, "subBoolean") ||
      !strcmp(name, "addBoolean")) {
    write_word(j, format(j, "!.%s(", name));
    expect(j, "(");
    if (!strcmp(name, "addBoolean") && strcmp(operation(j, 2), "boolean")) {
      error(j, "expected boolean");
    }
    expect(j, ")");
    write_word(j, ")");
    return !strcmp(name, "getData")      ? "byte[]"
           : !strcmp(name, "subBoolean") ? "boolean"
                                         : "void";
  }
  if (!strcmp(name, "addMatrix")) {
    expect(j, "(");
    write_word(j, "!.putMatrix(");
    if (!rs_matrix(j, operation(j, 2))) {
      error(j, "expected a RenderScript matrix");
    }
    expect(j, ")");
    write_word(j, ")");
    return "void";
  }
  if (!strncmp(name, "subMatrix", 9)) {
    const char *owner = format(j, "%s%s", rs_package, name + 3);
    int width = rs_matrix(j, owner);
    if (!width) {
      error(j, "unknown FieldPacker matrix");
    }
    expect(j, "(");
    expect(j, ")");
    write_word(j, format(j, "!.takeMatrix(new %s())", rs_matrix_type(j, width)));
    return owner;
  }
  int add = !strncmp(name, "add", 3);
  if (!add && strncmp(name, "sub", 3)) {
    return NULL;
  }
  const char *suffix = name + 3;
  for (size_t i = 0; i < sizeof rs_packed_types / sizeof *rs_packed_types; i++) {
    const RsPackedType *t = rs_packed_types + i;
    if (!add && t->mode == 1) {
      continue;
    }
    if (!strcmp(suffix, t->suffix)) {
      expect(j, "(");
      if (!add) {
        expect(j, ")");
        write_word(j, format(j, "!.take(%d,%d)", t->bytes, t->mode));
        return t->element;
      }
      size_t start = j->length;
      const char *type = operation(j, 2);
      Name *vec = rs_vector(j, type);
      if (vec) {
        if (strcmp(vec->type, t->element)) {
          error(j, "wrong FieldPacker vector type");
        }
        wrap(j, start, "!.putVector(",
             format(j, ",%d,%d,%d)", vec->arity, t->bytes, t->mode));
      } else {
        if (!rs_packer_widens(type, t->element)) {
          error(j, "invalid FieldPacker scalar type");
        }
        wrap(j, start, "!.put(", format(j, ",%d,%d)", t->bytes, t->mode));
      }
      expect(j, ")");
      return "void";
    }
    if (!add && !strncmp(suffix, t->vector, strlen(t->vector))) {
      const char *owner = format(j, "%s%s", rs_package, suffix);
      Name *vec = rs_vector(j, owner);
      if (!vec) {
        error(j, "unknown FieldPacker vector");
      }
      expect(j, "(");
      expect(j, ")");
      write_word(j, format(j, "!.takeVector(new %s(),%d,%d,%d)", vec->base, vec->arity,
                           t->bytes, t->mode));
      return owner;
    }
  }
  error(j, "unsupported FieldPacker method");
  return NULL;
}

/* Keep the signed byte[] live. Alignment markers are independent of the
 * bytes, toggle on padding and are consumed in reverse by subalign. */
static const char rs_packer_storage[] =
    "class $RsPacker{private data:number[];private pos:number;private pad:boolean[];"
    "private scratch:DataView=new DataView(new ArrayBuffer(8));"
    "constructor(value:any){if(value===null)throw new Error('NullPointerException');"
    "if(typeof value==='number'){if(value<0)throw new "
    "Error('NegativeArraySizeException');"
    "this.data=new "
    "Array<number>(value).fill(0);this.pos=0;}else{this.data=value;this.pos=value."
    "length;}"
    "this.pad=new Array<boolean>(this.data.length).fill(false);}"
    "getData():number[]{return this.data;}"
    "private move(pos:number,arg:number){if(pos<0||pos>this.data.length)throw new "
    "$JavaThrowable('android.renderscript.RSIllegalArgumentException','out of range "
    "argument: '+arg,null);this.pos=pos;}"
    "reset(i:number=0){this.move(i,i);}skip(i:number){this.move((this.pos+i)|0,i);}"
    "private badAlignment(n:number){throw new "
    "$JavaThrowable('android.renderscript.RSIllegalArgumentException',"
    "'argument must be a non-negative non-zero power of 2: '+n,null);}"
    "align(n:number){if(n<=0||(n&(n-1))!==0)this.badAlignment(n);"
    "while((this.pos&(n-1))!==0){const p=this.pos++;if(p<0)throw new "
    "Error('IndexOutOfBoundsException');"
    "this.pad[p]=!this.pad[p];if(p>=this.data.length)throw new "
    "Error('ArrayIndexOutOfBoundsException');this.data[p]=0;}}"
    "subalign(n:number){if((n&(n-1))!==0)this.badAlignment(n);"
    "this.pos&=-n;while(this.pos>0&&this.pad[this.pos-1])this.pad[--this.pos]=false;}"
    "addBoolean(b:boolean){this.put(b?1:0,1,0);}subBoolean():boolean{return "
    "this.take(1,0)===1;}"
    /* Android advances the cursor for each individual byte, including the
     * access which throws. A failed multi-byte write can leave a prefix. */
    "put(v:number,n:number,mode:number){"
    "if(mode===1&&(v<0||(n<8&&v>=2**(8*n))))throw new "
    "$JavaThrowable('java.lang.IllegalArgumentException','Saving value out of range "
    "for type',null);"
    "if(n>1)this.align(n);const d=this.scratch;"
    "if(mode===2){if(n===4)d.setFloat32(0,v,true);else d.setFloat64(0,v,true);}"
    "else if(n===1)d.setInt8(0,v);else if(n===2)d.setInt16(0,v,true);"
    "else{if(n===8){if(!Number.isSafeInteger(v))throw new Error('long outside exact "
    "numeric range');"
    "d.setInt32(4,Math.floor(v/4294967296),true);}d.setUint32(0,v,true);}"
    "for(let i=0;i<n;i++){const p=this.pos++;if(p<0||p>=this.data.length)throw new "
    "Error('ArrayIndexOutOfBoundsException');"
    "this.data[p]=d.getInt8(i);}}"
    "take(n:number,mode:number):number{this.subalign(n);const d=this.scratch;"
    "for(let i=n-1;i>=0;i--){const p=--this.pos;if(p<0||p>=this.data.length)throw new "
    "Error('ArrayIndexOutOfBoundsException');"
    "d.setInt8(i,this.data[p]);}"
    "if(mode===2)return n===4?d.getFloat32(0,true):d.getFloat64(0,true);"
    "if(n===1)return d.getInt8(0);if(n===2)return d.getInt16(0,true);if(n===4)return "
    "d.getInt32(0,true);"
    "const v=d.getInt32(4,true)*4294967296+d.getUint32(0,true);"
    "if(!Number.isSafeInteger(v))throw new Error('long outside exact numeric "
    "range');return v;}";

static const char rs_packer_objects[] =
    "putVector(v:any,count:number,n:number,mode:number){if(v===null)throw new "
    "Error('NullPointerException');"
    "this.put(v.x,n,mode);this.put(v.y,n,mode);if(count>=3)this.put(v.z,n,mode);if("
    "count===4)this.put(v.w,n,mode);}"
    "takeVector(v:any,count:number,n:number,mode:number):any{if(count===4)v.w=this."
    "take(n,mode);"
    "if(count>=3)v.z=this.take(n,mode);v.y=this.take(n,mode);v.x=this.take(n,mode);"
    "return v;}"
    "putMatrix(m:any){if(m===null)throw new Error('NullPointerException');const "
    "a=m.getArray();"
    "for(let i=0;i<a.length;i++)this.put(a[i],4,2);}"
    "takeMatrix(m:any):any{const a=m.getArray();for(let "
    "i=a.length-1;i>=0;i--)a[i]=this.take(4,2);return m;}}";
