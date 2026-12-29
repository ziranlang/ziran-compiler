/* android.opengl.Matrix operates on ranges of Java float arrays. Select the
 * source/destination overload from the third argument, before float promotion. */
static void gl_matrix_call(Java *j, const char *name, int arity) {
  int pairs = !strcmp(name, "length")         ? 0
              : !strncmp(name, "multiply", 8) ? 3
              : arity == 4                    ? 2
                                              : 1;
  int overloaded = !strcmp(name, "scaleM") || !strcmp(name, "translateM") ||
                   !strcmp(name, "rotateM");
  int count = 0;
  size_t start = j->length;
  expect(j, "(");
  write_word(j, "(");
  if (!token_is(&j->l, ")")) {
    do {
      if (count) {
        write_word(j, ",");
      }
      size_t pos = j->length;
      int null = token_is(&j->l, "null");
      const char *arg = operation(j, 2);
      int array = null || !strcmp(arg, "float[]");
      if (overloaded && count == 2 && array) {
        pairs++;
        arity += 2;
      }
      if (count < 2 * pairs) {
        if ((count & 1) ? !integral(arg) : !array) {
          error(j, "expected float array and integer offset");
        }
      } else if (integral(arg) || !strcmp(arg, "long")) {
        wrap(j, pos, "Math.fround(", ")");
      } else if (strcmp(arg, "float")) {
        error(j, "expected float matrix argument");
      }
      count++;
    } while (take(j, ","));
  }
  expect(j, ")");
  if (count != arity) {
    error(j, "invalid Matrix method arity");
  }
  write_word(j, ")");
  wrap(j, start, format(j, "$gl_%s%s", name, overloaded && pairs == 1 ? "InPlace" : ""),
       "");
}

static const char graphics_product_support[] =
    "function $gl_check(a:number[]|null,o:number,n:number=16,argument:boolean=false){"
    "if(a===null||o<0||o+n>a!.length)throw new "
    "Error(argument?'IllegalArgumentException':"
    "a===null?'NullPointerException':'ArrayIndexOutOfBoundsException');}"
    /* Both multiply methods read all overlapping inputs before writing. Unlike
     * RenderScript the initial value is the first product, preserving -0. */
    "function "
    "$gl_product(d:number[]|null,o:number,a:number[]|null,p:number,b:number[]|null,q:"
    "number,n:number){"
    "$gl_check(d,o,n,true);$gl_check(a,p,16,true);$gl_check(b,q,n,true);"
    "const tmp=(d===a&&o<p+16&&p<o+n)||(d===b&&o<q+n&&q<o+n);"
    "const out=tmp?new Array<number>(n):d!,k=tmp?0:o;"
    /* Each group of four right-hand values feeds all four rows. Load it once
     * and keep Java's left-to-right rounding at every product and addition. */
    "for(let i=0;i<n;i+=4){const x=b![q+i],y=b![q+i+1],z=b![q+i+2],w=b![q+i+3];"
    "for(let r=0;r<4;r++){const j=p+r;let v=Math.fround(a![j]*x);"
    "v=Math.fround(v+Math.fround(a![j+4]*y));v=Math.fround(v+Math.fround(a![j+8]*z));"
    "out[k+i+r]=Math.fround(v+Math.fround(a![j+12]*w));}}"
    "if(tmp)for(let i=0;i<n;i++)d![o+i]=out[i];}";

/* Android distinguishes checked argument errors in multiply and EulerM2
 * from Java array access failures in the remaining operations. */
static const char gl_matrix_support[] =
    "class $GLMatrix{}"
    "function $gl_setIdentityM(a:number[]|null,o:number){"
    "if(a===null)throw new Error('NullPointerException');"
    "for(let i=0;i<16;i++){if(o+i<0||o+i>=a.length)throw new "
    "Error('ArrayIndexOutOfBoundsException');a[o+i]=0;}"
    "for(let i=0;i<16;i+=5)a[o+i]=1;}"
    "function $gl_length(x:number,y:number,z:number){return Math.fround(Math.sqrt("
    "Math.fround(Math.fround(Math.fround(x*x)+Math.fround(y*y))+Math.fround(z*z))));}"
    "function "
    "$gl_transposeM(d:number[]|null,o:number,a:number[]|null,p:number){$gl_check(a,p);$"
    "gl_check("
    "d,o);"
    "for(let i=0;i<4;i++)for(let k=0;k<4;k++)d![o+i+k*4]=a![p+i*4+k];}"
    "function "
    "$gl_multiplyMM(d:number[]|null,o:number,a:number[]|null,p:number,b:number[]|null,"
    "q:number){$gl_"
    "product(d,o,a,p,b,q,16);}"
    "function "
    "$gl_multiplyMV(d:number[]|null,o:number,a:number[]|null,p:number,b:number[]|null,"
    "q:number){$gl_"
    "product(d,o,a,p,b,q,4);}"
    "function "
    "$gl_scaleM(d:number[]|null,o:number,a:number[]|null,p:number,x:number,y:number,z:"
    "number){"
    "$gl_check(a,p);$gl_check(d,o);for(let i=0;i<4;i++){d![o+i]=Math.fround(a![p+i]*x);"
    "d![o+i+4]=Math.fround(a![p+i+4]*y);d![o+i+8]=Math.fround(a![p+i+8]*z);d![o+i+12]="
    "a![p+i+"
    "12];}}"
    "function "
    "$gl_scaleMInPlace(a:number[]|null,p:number,x:number,y:number,z:number){$gl_scaleM("
    "a,p,"
    "a,p,x,y,z);}"
    "function "
    "$gl_translateM(d:number[]|null,o:number,a:number[]|null,p:number,x:number,y:"
    "number,z:number)"
    "{"
    "$gl_check(a,p);$gl_check(d,o);if(d!==a||o!==p)for(let "
    "i=0;i<12;i++)d![o+i]=a![p+i];"
    "for(let "
    "i=p;i<p+4;i++)d![o+12+i-p]=Math.fround(Math.fround(Math.fround(Math.fround(a![i]*"
    "x)+"
    "Math.fround(a![i+4]*y))+Math.fround(a![i+8]*z))+a![i+12]);}"
    "function "
    "$gl_translateMInPlace(a:number[]|null,p:number,x:number,y:number,z:number){$gl_"
    "translateM(a,p,a,p,x,y,z);}";

static const char gl_rotation_support[] =
    "function "
    "$gl_setRotateM(a:number[]|null,o:number,deg:number,x:number,y:number,z:number){"
    "$gl_setIdentityM(a,o);const v=Math.fround(deg*Math.fround(Math.PI/180)),"
    "s=Math.fround(Math.sin(v)),c=Math.fround(Math.cos(v));"
    "if(x===1&&y===0&&z===0){a![o+5]=c;a![o+10]=c;a![o+6]=s;a![o+9]=-s;return;}"
    "if(x===0&&y===1&&z===0){a![o]=c;a![o+10]=c;a![o+8]=s;a![o+2]=-s;return;}"
    "if(x===0&&y===0&&z===1){a![o]=c;a![o+5]=c;a![o+1]=s;a![o+4]=-s;return;}"
    "const "
    "k=Math.fround(1/"
    "$gl_length(x,y,z));x=Math.fround(x*k);y=Math.fround(y*k);z=Math.fround(z*k);"
    "const "
    "f=Math.fround(1-c),xy=Math.fround(Math.fround(x*y)*f),yz=Math.fround(Math.fround("
    "y*z)*f),"
    "zx=Math.fround(Math.fround(z*x)*f),xs=Math.fround(x*s),ys=Math.fround(y*s),zs="
    "Math.fround(z*s);"
    "a![o]=Math.fround(Math.fround(Math.fround(x*x)*f)+c);a![o+1]=Math.fround(xy+zs);a!"
    "[o+"
    "2]=Math.fround(zx-ys);"
    "a![o+4]=Math.fround(xy-zs);a![o+5]=Math.fround(Math.fround(Math.fround(y*y)*f)+c);"
    "a!["
    "o+6]=Math.fround(yz+xs);"
    "a![o+8]=Math.fround(zx+ys);a![o+9]=Math.fround(yz-xs);a![o+10]=Math.fround(Math."
    "fround(Math.fround(z*z)*f)+c);}"
    "function "
    "$gl_rotateM(d:number[]|null,o:number,a:number[]|null,p:number,v:number,x:number,y:"
    "number,z:"
    "number){"
    "const b=new "
    "Array<number>(16);$gl_setRotateM(b,0,v,x,y,z);$gl_multiplyMM(d,o,a,p,b,0);}"
    "function "
    "$gl_rotateMInPlace(a:number[]|null,p:number,v:number,x:number,y:number,z:number){$"
    "gl_"
    "rotateM(a,p,a,p,v,x,y,z);}"
    /* The deprecated API swaps the two sine products. */
    "function "
    "$gl_euler(a:number[]|null,o:number,x:number,y:number,z:number,correct:boolean){"
    "$gl_check(a,o,16,correct);const k=Math.fround(Math.PI/180);"
    "x=Math.fround(x*k);y=Math.fround(y*k);z=Math.fround(z*k);"
    "const "
    "cx=Math.fround(Math.cos(x)),sx=Math.fround(Math.sin(x)),cy=Math.fround(Math.cos(y)"
    "),"
    "sy=Math.fround(Math.sin(y)),cz=Math.fround(Math.cos(z)),sz=Math.fround(Math.sin(z)"
    ");"
    "const u=Math.fround((correct?sx:cx)*sy),v=Math.fround((correct?cx:sx)*sy);"
    "a![o]=Math.fround(cy*cz);a![o+1]=Math.fround(-cy*sz);a![o+2]=sy;a![o+3]=0;"
    "a![o+4]=Math.fround(Math.fround(u*cz)+Math.fround(cx*sz));a![o+5]=Math.fround("
    "Math."
    "fround(-u*sz)+Math.fround(cx*cz));"
    "a![o+6]=Math.fround(-sx*cy);a![o+7]=0;a![o+8]=Math.fround(Math.fround(-v*cz)+Math."
    "fround(sx*sz));"
    "a![o+9]=Math.fround(Math.fround(v*sz)+Math.fround(sx*cz));a![o+10]=Math.fround(cx*"
    "cy);"
    "for(let i=11;i<15;i++)a![o+i]=0;a![o+15]=1;}"
    "function "
    "$gl_setRotateEulerM(a:number[]|null,o:number,x:number,y:number,z:number){$gl_"
    "euler(a,o,"
    "x,y,z,false);}"
    "function "
    "$gl_setRotateEulerM2(a:number[]|null,o:number,x:number,y:number,z:number){$gl_"
    "euler(a,"
    "o,x,y,z,true);}";

static const char gl_view_support[] =
    "function $gl_cross(a:number,b:number,c:number,d:number){return "
    "Math.fround(Math.fround(a*b)-Math.fround(c*d));}"
    "function "
    "$gl_setLookAtM(a:number[]|null,o:number,x:number,y:number,z:number,cx:number,cy:"
    "number,"
    "cz:number,"
    "ux:number,uy:number,uz:number){$gl_setIdentityM(a,o);"
    "let u=Math.fround(cx-x),v=Math.fround(cy-y),w=Math.fround(cz-z);const "
    "f=Math.fround(1/$gl_length(u,v,w));"
    "u=Math.fround(u*f);v=Math.fround(v*f);w=Math.fround(w*f);"
    "let r=$gl_cross(v,uz,w,uy),s=$gl_cross(w,ux,u,uz),t=$gl_cross(u,uy,v,ux);"
    "const "
    "k=Math.fround(1/"
    "$gl_length(r,s,t));r=Math.fround(r*k);s=Math.fround(s*k);t=Math.fround(t*k);"
    "a![o]=r;a![o+1]=$gl_cross(s,w,t,v);a![o+2]=-u;a![o+4]=s;a![o+5]=$gl_cross(t,u,r,w)"
    ";a![o+"
    "6]=-v;"
    "a![o+8]=t;a![o+9]=$gl_cross(r,v,s,u);a![o+10]=-w;$gl_translateMInPlace(a,o,-x,-y,-"
    "z);"
    "}"
    "function "
    "$gl_projection(a:number[]|null,o:number,l:number,r:number,b:number,t:number,n:"
    "number,f:"
    "number,p:boolean){"
    "if(l===r||b===t||n===f||(p&&(n<=0||f<=0)))throw new "
    "Error('IllegalArgumentException');"
    "$gl_setIdentityM(a,o);const "
    "x=Math.fround(1/Math.fround(r-l)),y=Math.fround(1/Math.fround(t-b)),"
    "z=Math.fround(1/"
    "Math.fround(p?n-f:f-n)),u=Math.fround(r+l),v=Math.fround(t+b),w=Math.fround(f+n);"
    "if(p){a![o]=Math.fround(2*Math.fround(n*x));a![o+5]=Math.fround(2*Math.fround(n*y)"
    ");"
    "a![o+8]=Math.fround(u*x);a![o+9]=Math.fround(v*y);a![o+10]=Math.fround(w*z);a![o+"
    "11]=-"
    "1;"
    "a![o+14]=Math.fround(2*Math.fround(Math.fround(f*n)*z));a![o+15]=0;}else{"
    "a![o]=Math.fround(2*x);a![o+5]=Math.fround(2*y);a![o+10]=Math.fround(-2*z);"
    "a![o+12]=Math.fround(-u*x);a![o+13]=Math.fround(-v*y);a![o+14]=Math.fround(-w*z);}"
    "}"
    "function "
    "$gl_orthoM(a:number[]|null,o:number,l:number,r:number,b:number,t:number,n:number,"
    "f:"
    "number){"
    "$gl_projection(a,o,l,r,b,t,n,f,false);}"
    "function "
    "$gl_frustumM(a:number[]|null,o:number,l:number,r:number,b:number,t:number,n:"
    "number,f:"
    "number){"
    "$gl_projection(a,o,l,r,b,t,n,f,true);}"
    "function "
    "$gl_perspectiveM(a:number[]|null,o:number,v:number,r:number,n:number,f:number){$"
    "gl_"
    "setIdentityM(a,o);"
    "const "
    "k=Math.fround(1/Math.fround(Math.tan(v*(Math.PI/360)))),d=Math.fround(1/"
    "Math.fround(n-f));"
    "a![o]=Math.fround(k/"
    "r);a![o+5]=k;a![o+10]=Math.fround(Math.fround(f+n)*d);a![o+11]=-1;"
    "a![o+14]=Math.fround(Math.fround(Math.fround(2*f)*n)*d);a![o+15]=0;}";

/* API 37 invertM subtracts two rounded sums of three products per minor.
 * The last four entries use a different summation order on each side.
 * The permutations below index the same three columns with one omitted. */
static const char gl_inverse_support[] =
    "function "
    "$gl_invertM(d:number[]|null,o:number,a:number[]|null,p:number){$gl_check(a,p);"
    "const v=new Array<number>(16),b=new Array<number>(16);"
    "for(let i=0;i<16;i++)v[i]=a![p+4*(i%4)+Math.floor(i/4)];"
    "for(let i=0;i<16;i++){const row=i>>2,col=i%4,h=row<2?8:0,k=4*(row^1);"
    "const c=[col===0?1:0,col<=1?2:1,col<=2?3:2];let diff=0;"
    "for(let side=0;side<2;side++){let sum=0;const flip=(row+col+side)&1;"
    "for(let j=0;j<3;j++){const x=i<12?j:(j+1+((col+side)&1))%3;"
    "const y=(x+1+flip)%3,z=(x+2-flip)%3;"
    "const term=Math.fround(Math.fround(v[h+c[y]]*v[h+4+c[z]])*v[k+c[x]]);"
    "sum=j===0?term:Math.fround(sum+term);}diff=side===0?sum:Math.fround(diff-sum);}b["
    "i]=diff;}"
    "let det=Math.fround(v[0]*b[0]);for(let "
    "i=1;i<4;i++)det=Math.fround(det+Math.fround(v[i]*b[i]));"
    "if(det===0)return false;$gl_check(d,o);const inv=Math.fround(1/det);"
    "for(let i=0;i<16;i++)d![o+i]=Math.fround(b[i]*inv);return true;}";

static void emit_gl_matrix(Java *j) {
  wrap(j, 0, gl_inverse_support, "");
  wrap(j, 0, gl_view_support, "");
  wrap(j, 0, gl_rotation_support, "");
  wrap(j, 0, gl_matrix_support, "");
}
