/* Matrix44 is the row-major, Java-only transform in android.graphics.
 * Its array arguments require exact lengths and its mutators return this. */
static const char *matrix44_member(Java *j, const char *name) {
  static const struct {
    const char *name, *args, *result;
  } methods[] = {{"getValues", "a", "void"},
                 {"setValues", "a", "void"},
                 {"get", "ii", "float"},
                 {"set", "iif", "void"},
                 {"reset", "", "void"},
                 {"isIdentity", "", "boolean"},
                 {"invert", "", "boolean"},
                 {"map", "ffffa", "void"},
                 {"concat", "m", "android.graphics.Matrix44"},
                 {"scale", "fff", "android.graphics.Matrix44"},
                 {"translate", "fff", "android.graphics.Matrix44"},
                 {"rotate", "ffff", "android.graphics.Matrix44"},
                 {"equals", "o", "boolean"},
                 {"hashCode", "", "int"}};

  for (size_t i = 0; i < sizeof methods / sizeof *methods; i++) {
    if (strcmp(name, methods[i].name)) {
      continue;
    }
    size_t start = j->length;
    expect(j, "(");
    write_word(j, "(");
    int count = 0;
    if (!token_is(&j->l, ")")) {
      do {
        char param = methods[i].args[count];
        if (!param) {
          error(j, "too many Matrix44 arguments");
        }
        if (count++) {
          write_word(j, ",");
        }
        int null = token_is(&j->l, "null");
        size_t pos = j->length;
        const char *arg = operation(j, 2);
        if (param == 'f' && (integral(arg) || !strcmp(arg, "long"))) {
          wrap(j, pos, "Math.fround(", ")");
        } else if ((param == 'f' && strcmp(arg, "float")) ||
                   (param == 'i' && !integral(arg)) ||
                   (param == 'a' && !null && strcmp(arg, "float[]")) ||
                   (param == 'm' && !null && graphics_kind(j, arg) != GRAPH_MATRIX44)) {
          error(j, "invalid Matrix44 argument");
        }
      } while (take(j, ","));
    }
    expect(j, ")");
    write_word(j, ")");
    if (!strcmp(name, "map") && count == 4) {
      wrap(j, start, ".map4", "");
      return "float[]";
    }
    if (methods[i].args[count]) {
      error(j, "missing Matrix44 argument");
    }
    wrap(j, start, format(j, ".%s", name), "");
    return methods[i].result;
  }
  if (!strcmp(name, "map4")) {
    error(j, "unknown Matrix44 method");
  }
  return NULL;
}

static const char graphics_matrix44_support[] =
    "class $GraphicsMatrix44{private a:number[]=new Array<number>(16);"
    "constructor(){this.reset();}"
    "reset(){for(let i=0;i<16;i++)this.a[i]=i%5===0?1:0;}"
    "isIdentity(){for(let i=0;i<16;i++)if(this.a[i]!== (i%5===0?1:0))return "
    "false;return true;}"
    "private check(a:number[]|null,n:number){if(a===null)throw new "
    "Error('NullPointerException');"
    "if(a.length!==n)throw new Error('IllegalArgumentException');}"
    "setValues(a:number[]|null){this.check(a,16);for(let i=0;i<16;i++)this.a[i]=a![i];}"
    "getValues(a:number[]|null){this.check(a,16);for(let i=0;i<16;i++)a![i]=this.a[i];}"
    "private index(r:number,c:number){if(r<0||r>3||c<0||c>3)throw new "
    "Error('IllegalArgumentException');return 4*r+c;}"
    "get(r:number,c:number){return this.a[this.index(r,c)];}"
    "set(r:number,c:number,v:number){this.a[this.index(r,c)]=v;}"
    /* Arrays.equals compares canonical NaNs as equal and separates signed zeros. */
    "equals(other:any):boolean{if(!(other instanceof $GraphicsMatrix44))return false;"
    "for(let i=0;i<16;i++){const x=this.a[i],y=other.a[i];"
    "if(x===y?x===0&&1/x!==1/y:x===x||y===y)return false;}return true;}"
    "hashCode(){let sum=0;for(let i=0;i<16;i++)sum=(sum+$javaI32(this.a[i]))|0;return "
    "sum;}"
    "private row(i:number,x:number,y:number,z:number,w:number){const a=this.a;"
    "let v=Math.fround(Math.fround(x*a[i])+Math.fround(y*a[i+1]));"
    "v=Math.fround(v+Math.fround(z*a[i+2]));return "
    "Math.fround(v+Math.fround(w*a[i+3]));}"
    "map(x:number,y:number,z:number,w:number,d:number[]|null){this.check(d,4);"
    "for(let i=0;i<4;i++)d![i]=this.row(i*4,x,y,z,w);}"
    "map4(x:number,y:number,z:number,w:number){const d=new "
    "Array<number>(4);this.map(x,y,z,w,d);return d;}"
    "translate(x:number,y:number,z:number):$GraphicsMatrix44{"
    "for(let i=0;i<16;i+=4)this.a[i+3]=this.row(i,x,y,z,1);return this;}"
    "scale(x:number,y:number,z:number):$GraphicsMatrix44{const a=this.a;"
    "for(let "
    "i=0;i<16;i+=4){a[i]=Math.fround(a[i]*x);a[i+1]=Math.fround(a[i+1]*y);a[i+2]=Math."
    "fround(a[i+2]*z);}return this;}"
    /* (AB)^T = B^T A^T. Reversing operands lets both APIs use one product
     * while preserving the snapshot needed for self-concatenation. */
    "private product(b:number[]):$GraphicsMatrix44{const out=new Array<number>(16);"
    "$gl_product(out,0,b,0,this.a,0,16);this.a=out;return this;}"
    "concat(b:$GraphicsMatrix44|null):$GraphicsMatrix44{if(b===null)throw new "
    "Error('NullPointerException');return this.product(b.a);}"
    /* Android divides by the sum of the three axis components. */
    "rotate(deg:number,x:number,y:number,z:number):$GraphicsMatrix44{const "
    "n=Math.fround(Math.fround(x+y)+z);"
    "x=Math.fround(x/n);y=Math.fround(y/n);z=Math.fround(z/n);const r=deg*Math.PI/180;"
    "const c=Math.fround(Math.cos(r)),s=Math.fround(Math.sin(r)),t=Math.fround(1-c);"
    "const u=Math.fround(t*x),v=Math.fround(t*y),w=Math.fround(t*z);"
    "const xy=Math.fround(u*y),xz=Math.fround(u*z),yz=Math.fround(v*z);"
    "const sx=Math.fround(s*x),sy=Math.fround(s*y),sz=Math.fround(s*z);"
    "return "
    "this.product([Math.fround(Math.fround(u*x)+c),Math.fround(xy-sz),Math.fround(xz+"
    "sy),0,"
    "Math.fround(xy+sz),Math.fround(Math.fround(v*y)+c),Math.fround(yz-sx),0,"
    "Math.fround(xz-sy),Math.fround(yz+sx),Math.fround(Math.fround(w*z)+c),0,0,0,0,1]);"
    "}"
    /* Six ordered 2x2 minors for each row pair. The determinant in Matrix44
     * uses a different rounding order from OpenGL and RenderScript. */
    "invert():boolean{const a=this.a,b=new Array<number>(12);let k=0;"
    "for(let p=0;p<16;p+=8)for(let i=0;i<3;i++)for(let j=i+1;j<4;j++)"
    "b[k++]=Math.fround(Math.fround(a[p+i]*a[p+4+j])-Math.fround(a[p+j]*a[p+4+i]));"
    "let det=Math.fround(b[0]*b[11]);for(let i=1;i<6;i++){const "
    "v=Math.fround(b[i]*b[11-i]);"
    "det=Math.fround(i===1||i===4?det-v:det+v);}if(det===0)return false;"
    "const inv=Math.fround(1/det),out=new Array<number>(16);"
    "for(let r=0;r<4;r++){const x=r===0?1:0,y=r<2?2:1,z=r<3?3:2;"
    "for(let c=0;c<4;c++){const p=4*(c^1),h=c<2?6:0;"
    "const "
    "u=Math.fround(a[p+x]*b[h+(r<2?5:6-r)]),v=Math.fround(a[p+y]*b[h+(r===0?4:z-1)]),"
    "w=Math.fround(a[p+z]*b[h+(r===0?3:y-1)]);"
    "const "
    "minor=(r+c)%2===0?Math.fround(Math.fround(u-v)+w):Math.fround(Math.fround(-u+v)-w)"
    ";"
    "out[4*r+c]=Math.fround(minor*inv);}}this.a=out;return true;}}";
