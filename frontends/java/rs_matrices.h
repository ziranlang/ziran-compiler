/* RenderScript matrices are Java value classes. Keep the Android operation
 * order and array aliasing here, using the shared Java binary32 conversion. */
static int rs_matrix(Java *j, const char *name) {
  if (!name || java_profile() == JAVA_JDK) {
    return 0;
  }
  if (!strncmp(name, rs_package, sizeof rs_package - 1)) {
    name += sizeof rs_package - 1;
  } else {
    if (strncmp(name, "Matrix", 6)) {
      return 0;
    }
    Name *import = lookup(j->declared_types, name);
    if (import) {
      if (!import->type || strncmp(import->type, rs_package, sizeof rs_package - 1)) {
        return 0;
      }
      name = import->type + sizeof rs_package - 1;
    } else if (!lookup(j->imports, "android.renderscript")) {
      return 0;
    }
  }
  return !strncmp(name, "Matrix", 6) && name[6] >= '2' && name[6] <= '4' &&
                 !strcmp(name + 7, "f")
             ? name[6] - '0'
             : 0;
}

static const char *rs_matrix_type(Java *j, int n) {
  j->rs_matrices |= 1u << n;
  j->numeric |= 1;
  return format(j, "$RsMatrix%df", n);
}

static void rs_matrix_constructor(Java *j, int n, Lexer look) {
  while (j->l.token.start < look.token.start) {
    next(j);
  }
  expect(j, "(");
  write_word(j, format(j, "new %s(", rs_matrix_type(j, n)));
  if (!token_is(&j->l, ")")) {
    write_word(j, "true,");
    int is_null = token_is(&j->l, "null");
    const char *type = operation(j, 2);
    if (!is_null && strcmp(type, "float[]")) {
      error(j, "matrix constructor requires a float array");
    }
  }
  expect(j, ")");
  write_word(j, ")");
}

static const char *rs_matrix_member(Java *j, int n, const char *name) {
  /* Signature characters distinguish Java float promotion, integer indices
   * and matrix arguments. A suffix may be omitted for smaller overloads. */
  static const struct {
    const char *name, *args, *arities[3], *result;
  } methods[] = {{"getArray", "", {"0", "0", "0"}, "float[]"},
                 {"get", "ii", {"2", "2", "2"}, "float"},
                 {"set", "iif", {"3", "3", "3"}, "void"},
                 {"loadIdentity", "", {"0", "0", "0"}, "void"},
                 {"load", "m", {"1", "1", "1"}, "void"},
                 {"loadMultiply", "mm", {"2", "2", "2"}, "void"},
                 {"multiply", "m", {"1", "1", "1"}, "void"},
                 {"loadRotate", "ffff", {"1", "14", "4"}, "void"},
                 {"rotate", "ffff", {"1", "14", "4"}, "void"},
                 {"loadScale", "fff", {"2", "23", "3"}, "void"},
                 {"scale", "fff", {"2", "23", "3"}, "void"},
                 {"loadTranslate", "fff", {"", "2", "3"}, "void"},
                 {"translate", "fff", {"", "2", "3"}, "void"},
                 {"transpose", "", {"0", "0", "0"}, "void"},
                 {"loadOrtho", "ffffff", {"", "", "6"}, "void"},
                 {"loadOrthoWindow", "ii", {"", "", "2"}, "void"},
                 {"loadFrustum", "ffffff", {"", "", "6"}, "void"},
                 {"loadPerspective", "ffff", {"", "", "4"}, "void"},
                 {"loadProjectionNormalized", "ii", {"", "", "2"}, "void"},
                 {"inverse", "", {"", "", "0"}, "boolean"},
                 {"inverseTranspose", "", {"", "", "0"}, "boolean"}};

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
        char parameter = methods[i].args[count];
        if (!parameter) {
          error(j, "too many matrix arguments");
        }
        if (count++) {
          write_word(j, ",");
        }
        size_t pos = j->length;
        int is_null = token_is(&j->l, "null");
        const char *type = operation(j, 2);
        if (parameter == 'm') {
          int width = rs_matrix(j, type);
          if (!is_null && width != n) {
            error(j, "incompatible matrix dimensions");
          }
        } else if (parameter == 'i') {
          if (!integral(type)) {
            error(j, "integer matrix argument required");
          }
        } else if (integral(type) || !strcmp(type, "long")) {
          wrap(j, pos, "$javaF32(", ")");
        } else if (!strcmp(type, "double")) {
          error(j, "matrix argument requires a float");
        }
      } while (take(j, ","));
    }
    expect(j, ")");
    write_word(j, ")");
    if (!strchr(methods[i].arities[n - 2], '0' + count)) {
      error(j, "invalid matrix overload");
    }
    int planar = count == 1 && (!strcmp(name, "rotate") || !strcmp(name, "loadRotate"));
    wrap(j, start, format(j, "!.%s%s", name, planar ? "Plane" : ""), "");
    return methods[i].result;
  }
  if (!strcmp(name, "rotatePlane") || !strcmp(name, "loadRotatePlane")) {
    error(j, "unknown matrix method");
  }
  return NULL;
}

static const char rs_matrix_support[] =
    "class $RsMatrix {private n:number;protected a:number[];"
    "constructor(n:number,copy:boolean=false,src:number[]|null=null){this.n=n;"
    "this.a=new Array<number>(n*n).fill(0);if(copy){"
    "if(src===null)throw new Error('NullPointerException');"
    "if(src.length<n*n)throw new Error('ArrayIndexOutOfBoundsException');"
    "for(let i=0;i<n*n;i++)this.a[i]=src[i];}else this.loadIdentity();}"
    "getArray(){return this.a;}"
    "private index(x:number,y:number){const i=(x*this.n+y)|0;"
    "if(i<0||i>=this.a.length)throw new Error('ArrayIndexOutOfBoundsException');return "
    "i;}"
    "get(x:number,y:number){return this.a[this.index(x,y)];}"
    "set(x:number,y:number,v:number){this.a[this.index(x,y)]=v;}"
    "loadIdentity(){this.a.fill(0);for(let i=0;i<this.n;i++)this.a[i*(this.n+1)]=1;}"
    "load(m:$RsMatrix|null){if(m===null)throw new Error('NullPointerException');"
    "for(let i=0;i<this.a.length;i++)this.a[i]=m.a[i];}"
    "transpose(){const n=this.n,a=this.a;for(let i=0;i<n;i++)for(let k=i+1;k<n;k++){"
    "const v=a[i*n+k];a[i*n+k]=a[k*n+i];a[k*n+i]=v;}}"
    /* loadMultiply writes each column before reading the next. multiply
     * instead snapshots all columns, even when the right operand is this.
     * Use the ZX rounding intrinsic for both operations in the inner loop. */
    "loadMultiply(l:$RsMatrix|null,r:$RsMatrix|null){"
    "if(l===null||r===null)throw new Error('NullPointerException');"
    "const n=this.n,a=l.a,b=r.a,col=new Array<number>(n);"
    "for(let i=0;i<n*n;i+=n){for(let y=0;y<n;y++){let v=0;"
    "for(let j=0;j<n;j++)v=Math.fround(v+Math.fround(a[j*n+y]*b[i+j]));col[y]=v;}"
    "for(let y=0;y<n;y++)this.a[i+y]=col[y];}}"
    "multiply(m:$RsMatrix|null){const t=new "
    "$RsMatrix(this.n);t.loadMultiply(this,m);this.load(t);}"
    "loadScale(x:number,y:number,z:number=1){this.loadIdentity();this.a[0]=x;"
    "this.a[this.n+1]=y;if(this.n>2)this.a[2*this.n+2]=z;}"
    "scale(x:number,y:number,z:number=1){const t=new "
    "$RsMatrix(this.n);t.loadScale(x,y,z);this.multiply(t);}"
    "loadTranslate(x:number,y:number,z:number=0){this.loadIdentity();const "
    "k=this.n*(this.n-1);"
    "this.a[k]=x;this.a[k+1]=y;if(this.n===4)this.a[k+2]=z;}"
    "translate(x:number,y:number,z:number=0){const t=new "
    "$RsMatrix(this.n);t.loadTranslate(x,y,z);this.multiply(t);}"
    "loadRotatePlane(deg:number){this.loadIdentity();const "
    "v=$javaF32(deg*$javaF32(Math.PI/180));"
    "const c=$javaF32(Math.cos(v)),s=$javaF32(Math.sin(v));"
    "this.a[0]=c;this.a[1]=-s;this.a[this.n]=s;this.a[this.n+1]=c;}"
    "rotatePlane(deg:number){const t=new "
    "$RsMatrix(this.n);t.loadRotatePlane(deg);this.multiply(t);}"
    /* API 37 only multiplies the axis by its reciprocal length when that
     * length equals one. Non-unit axes deliberately retain their magnitude. */
    "loadRotate(deg:number,x:number,y:number,z:number){this.loadIdentity();const "
    "a=this.a,n=this.n;"
    "const "
    "v=$javaF32(deg*$javaF32(Math.PI/"
    "180)),c=$javaF32(Math.cos(v)),s=$javaF32(Math.sin(v));"
    "const k=$javaF32(1-c),xy=$javaF32($javaF32(x*y)*k),yz=$javaF32($javaF32(y*z)*k),"
    "zx=$javaF32($javaF32(z*x)*k),xs=$javaF32(x*s),ys=$javaF32(y*s),zs=$javaF32(z*s);"
    "a[0]=$javaF32($javaF32($javaF32(x*x)*k)+c);a[1]=$javaF32(xy+zs);a[2]=$javaF32(zx-"
    "ys);"
    "a[n]=$javaF32(xy-zs);a[n+1]=$javaF32($javaF32($javaF32(y*y)*k)+c);a[n+2]=$javaF32("
    "yz+xs);"
    "a[2*n]=$javaF32(zx+ys);a[2*n+1]=$javaF32(yz-xs);a[2*n+2]=$javaF32($javaF32($"
    "javaF32(z*z)*k)+c);}"
    "rotate(d:number,x:number,y:number,z:number){const t=new "
    "$RsMatrix(this.n);t.loadRotate(d,x,y,z);this.multiply(t);}}";

static const char rs_matrix4_support[] =
    "class $RsMatrix4f extends $RsMatrix "
    "{constructor(copy:boolean=false,a:number[]|null=null){super(4,copy,a);}"
    "loadOrtho(l:number,r:number,b:number,t:number,n:number,f:number){this."
    "loadIdentity();"
    "const a=this.a,w=$javaF32(r-l),h=$javaF32(t-b),d=$javaF32(f-n);"
    "a[0]=$javaF32(2/w);a[5]=$javaF32(2/h);a[10]=$javaF32(-2/d);"
    "a[12]=$javaF32(-$javaF32(r+l)/w);a[13]=$javaF32(-$javaF32(t+b)/"
    "h);a[14]=$javaF32(-$javaF32(f+n)/d);}"
    "loadOrthoWindow(w:number,h:number){this.loadOrtho(0,$javaF32(w),$javaF32(h),0,-1,"
    "1);}"
    "loadFrustum(l:number,r:number,b:number,t:number,n:number,f:number){this."
    "loadIdentity();"
    "const a=this.a,w=$javaF32(r-l),h=$javaF32(t-b),d=$javaF32(f-n);"
    "a[0]=$javaF32($javaF32(2*n)/w);a[5]=$javaF32($javaF32(2*n)/h);"
    "a[8]=$javaF32($javaF32(r+l)/w);a[9]=$javaF32($javaF32(t+b)/h);"
    "a[10]=$javaF32(-$javaF32(f+n)/d);a[11]=-1;"
    "a[14]=$javaF32($javaF32($javaF32(-2*f)*n)/d);a[15]=0;}"
    "loadPerspective(deg:number,aspect:number,n:number,f:number){"
    "const top=$javaF32(n*$javaF32(Math.tan($javaF32(deg*Math.PI/360))));"
    "const right=$javaF32(top*aspect);this.loadFrustum(-right,right,-top,top,n,f);}"
    "loadProjectionNormalized(w:number,h:number){const t=new $RsMatrix(4);"
    "const "
    "ratio=w>h?$javaF32($javaF32(w)/$javaF32(h)):$javaF32($javaF32(h)/$javaF32(w));"
    "if(w>h)this.loadFrustum(-ratio,ratio,-1,1,1,100);else "
    "this.loadFrustum(-1,1,-ratio,ratio,1,100);"
    "t.loadRotate(180,0,1,0);this.loadMultiply(this,t);t.loadScale(-2,2,1);this."
    "loadMultiply(this,t);"
    "t.loadTranslate(0,0,2);this.loadMultiply(this,t);}"
    /* The platform expands each minor in cyclic order, rounding before
     * every subtraction. A singular inverse leaves the live array intact. */
    "private cofactor(i:number,j:number):number{const "
    "a=this.a,x=(i+1)%4,y=(i+2)%4,z=(i+3)%4;"
    "const p=4*((j+1)%4),q=4*((j+2)%4),r=4*((j+3)%4);"
    "const u=$javaF32($javaF32(a[y+q]*a[z+r])-$javaF32(a[y+r]*a[z+q]));"
    "const v=$javaF32($javaF32(a[y+p]*a[z+r])-$javaF32(a[y+r]*a[z+p]));"
    "const w=$javaF32($javaF32(a[y+p]*a[z+q])-$javaF32(a[y+q]*a[z+p]));"
    "const "
    "minor=$javaF32($javaF32($javaF32(a[x+p]*u)-$javaF32(a[x+q]*v))+$javaF32(a[x+r]*w))"
    ";"
    "return ((i+j)&1)!==0?-minor:minor;}"
    "private invert(transpose:boolean):boolean{const a=this.a,b=new Array<number>(16);"
    "for(let i=0;i<16;i++)b[i]=this.cofactor(Math.floor(i/4),i%4);"
    "let det=$javaF32(a[0]*b[0]);for(let "
    "i=1;i<4;i++)det=$javaF32(det+$javaF32(a[4*i]*b[i]));"
    "if(Math.abs(det)<1e-6)return false;const inv=$javaF32(1/det);"
    "for(let "
    "i=0;i<16;i++)a[i]=$javaF32(b[transpose?(i%4)*4+Math.floor(i/4):i]*inv);return "
    "true;}"
    "inverse(){return this.invert(false);}inverseTranspose(){return "
    "this.invert(true);}}";

static void emit_rs_matrices(Java *j) {
  if (!j->rs_matrices) {
    return;
  }
  if (j->rs_matrices & (1u << 4)) {
    wrap(j, 0, rs_matrix4_support, "");
  }
  for (int n = 2; n <= 3; n++) {
    if (j->rs_matrices & (1u << n)) {
      wrap(j, 0,
           format(j,
                  "class $RsMatrix%df extends $RsMatrix "
                  "{constructor(copy:boolean=false,a:number[]|null=null){super(%d,copy,"
                  "a);}}",
                  n, n),
           "");
    }
  }
  wrap(j, 0, rs_matrix_support, "");
}
