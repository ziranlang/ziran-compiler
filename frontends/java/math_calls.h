/* Numeric overloads are selected from the promoted Java operands. Keep each
 * argument in the emitted expression exactly once, including nested calls. */
static const char *java_math_call(Java *j) {
  if (!token_is(&j->l, "Math") && !token_is(&j->l, "StrictMath") &&
      !token_is(&j->l, "java")) {
    return NULL;
  }
  Lexer look;
  const char *method = sdk_call(j, "java.lang.Math", &look);
  if (!method) {
    method = sdk_call(j, "java.lang.StrictMath", &look);
  }
  if (!method && !token_is(&j->l, "java") &&
      !lookup(j->declared_types, j->l.token.text)) {
    method = sdk_call(j, j->l.token.text, &look);
  }
  if (!method) {
    return NULL;
  }

  /* d = double, f = float or double, n = numeric, i = checked integer. */
  static const struct {
    const char *name;
    char result;
    int arity;
  } calls[] = {
      {"abs", 'n', 1},
      {"min", 'n', 2},
      {"max", 'n', 2},
      {"clamp", 'n', 3},
      {"absExact", 'i', 1},
      {"incrementExact", 'i', 1},
      {"decrementExact", 'i', 1},
      {"negateExact", 'i', 1},
      {"addExact", 'i', 2},
      {"subtractExact", 'i', 2},
      {"multiplyExact", 'i', 2},
      {"divideExact", 'i', 2},
      {"floorDiv", 'i', 2},
      {"floorMod", 'i', 2},
      {"ceilDiv", 'i', 2},
      {"ceilMod", 'i', 2},
      {"floorDivExact", 'i', 2},
      {"ceilDivExact", 'i', 2},
      {"toIntExact", 'i', 1},
      {"multiplyFull", 'l', 2},
      {"floor", 'd', 1},
      {"ceil", 'd', 1},
      {"rint", 'd', 1},
      {"round", 'r', 1},
      {"sqrt", 'd', 1},
      {"cbrt", 'd', 1},
      {"sin", 'd', 1},
      {"cos", 'd', 1},
      {"tan", 'd', 1},
      {"acos", 'd', 1},
      {"asin", 'd', 1},
      {"atan", 'd', 1},
      {"atan2", 'd', 2},
      {"hypot", 'd', 2},
      {"sinh", 'd', 1},
      {"cosh", 'd', 1},
      {"tanh", 'd', 1},
      {"pow", 'd', 2},
      {"exp", 'd', 1},
      {"expm1", 'd', 1},
      {"log", 'd', 1},
      {"log10", 'd', 1},
      {"log1p", 'd', 1},
      {"toDegrees", 'd', 1},
      {"toRadians", 'd', 1},
      {"IEEEremainder", 'd', 2},
      {"signum", 'f', 1},
      {"copySign", 'f', 2},
      {"nextUp", 'f', 1},
      {"nextDown", 'f', 1},
      {"nextAfter", 'f', 2},
      {"getExponent", 'e', 1},
      {"ulp", 'f', 1},
      {"scalb", 'f', 2},
  };

  size_t i = 0, n = sizeof calls / sizeof *calls;
  while (i < n && strcmp(method, calls[i].name)) {
    i++;
  }
  if (i == n) {
    return NULL;
  }
  while (j->l.token.start < look.token.start) {
    next(j);
  }
  expect(j, "(");
  size_t at = j->length;
  int single = 0, wide = 0;
  for (int k = 0; k < calls[i].arity; k++) {
    if (k) {
      expect(j, ",");
      write_word(j, ",");
    }
    size_t argument = j->length;
    const char *type = operation(j, 2);
    if (!strcmp(type, "boolean") || !strcmp(type, "String")) {
      error(j, "numeric math argument required");
    }
    if (integral(type) &&
        (calls[i].result == 'f' || calls[i].result == 'e' || calls[i].result == 'r') &&
        !k && strcmp(method, "copySign")) {
      wrap(j, argument, "$javaF32(", ")");
    }
    if (k == 0 || strcmp(method, "nextAfter")) {
      wide |= !strcmp(type, "double");
      single |= !strcmp(type, "float");
    }
  }
  expect(j, ")");
  char result = calls[i].result;
  if (result == 'l') {
    if (wide || single) {
      error(j, "integer math argument required");
    }
    wrap(j, at, "((a:number,b:number)=>BigInt(a)*BigInt(b))(", ")");
    return "bigint";
  }
  int fp = wide || single;
  if (result == 'i' && fp) {
    error(j, "integer math argument required");
  }
  /* Unary operations with float and double overloads widen integral arguments to
   * float. For nextAfter only the starting value selects the overload. */
  int f = !wide && (single || result == 'f' || result == 'e' || result == 'r');
  const char *kind = result == 'i' || result == 'e' || (result == 'n' && !fp) ? "int"
                     : result == 'r' && !f                                    ? "number"
                     : result == 'r'                                          ? "int"
                     : result == 'd' || !f                                    ? "double"
                                                                              : "float";
  j->math_calls = 1;
  j->numeric |= 3;
  wrap(j, at,
       format(j, "$javaMath('%s',%d,", method,
              f                                       ? 32
              : !strcmp(kind, "int") && result != 'e' ? 0
                                                      : 64),
       ")");
  if (!strcmp(kind, "float")) {
    wrap(j, at, "$javaF32(", ")");
  }
  return kind;
}

static const char math_support[] =
    "function $checkedInt(x:number):number{if(x< -2147483648||x>2147483647)throw new "
    "Error('ArithmeticException');return x|0;} "
    "function $roundEven(x:number):number{if(!Number.isFinite(x)||x===0)return x;const "
    "lo=Math.floor(x),d=x-lo;const n=d<0.5||(d===0.5&&lo%2===0)?lo:lo+1;return "
    "n===0&&x<0?-0:n;} "
    "function $exponent(x:number,bits:number):number{const "
    "max=bits===32?127:1023;if(!Number.isFinite(x))return "
    "max+1;x=Math.abs(x);if(x<2**(1-max))return -max;let "
    "e=Math.floor(Math.log2(x));if(2**e>x)e--;else if(2**(e+1)<=x)e++;return e;} "
    "function $spacing(x:number,bits:number):number{if(!Number.isFinite(x))return "
    "Math.abs(x);const e=$exponent(x,bits);return "
    "2**(bits===32?Math.max(-126,e)-23:Math.max(-1022,e)-52);} "
    "function $nextJava(x:number,y:number,bits:number):number{if(x!==x||y!==y)return "
    "NaN;if(x===y)return y;const up=y>x;if(!Number.isFinite(x)){const "
    "cap=bits===32?3.4028234663852886e38:1.7976931348623157e308;return "
    "x<0?-cap:cap;}const mag=Math.abs(x),e=$exponent(x,bits);let "
    "step=$spacing(x,bits);if(e>(bits===32?-126:-1022)&&mag===2**e&&up===(x<0))step/"
    "=2;const n=up?x+step:x-step;return n===0&&x<0?-0:n;} "
    "function $javaMath(op:string,bits:number,x:number,y:number=0,z:number=0):number{ "
    "if(op==='abs')return bits===0?Math.abs(x)|0:Math.abs(x); "
    "if(op==='max')return Math.max(x,y);if(op==='min')return Math.min(x,y); "
    "if(op==='clamp'){if(y>z||y!==y||z!==z||(y===0&&z===0&&1/y>1/z))throw new "
    "Error('IllegalArgumentException');return Math.min(z,Math.max(x,y));} "
    "if(op==='absExact')return $checkedInt(Math.abs(x));if(op==='addExact')return "
    "$checkedInt(x+y);if(op==='subtractExact')return "
    "$checkedInt(x-y);if(op==='multiplyExact')return "
    "$checkedInt(x*y);if(op==='negateExact')return "
    "$checkedInt(-x);if(op==='incrementExact')return "
    "$checkedInt(x+1);if(op==='decrementExact')return "
    "$checkedInt(x-1);if(op==='toIntExact')return $checkedInt(x); "
    "if(op==='divideExact'||op==='floorDiv'||op==='ceilDiv'||op==='floorMod'||op==='"
    "ceilMod'||op==='ceilDivExact'||op==='floorDivExact'){ "
    "if(y===0)throw new Error('ArithmeticException');const "
    "q=op==='divideExact'?Math.trunc(x/y):op.startsWith('ceil')?Math.ceil(x/"
    "y):Math.floor(x/y);if(op.endsWith('Exact'))return "
    "$checkedInt(q);if(op.endsWith('Mod'))return (x-y*q)|0;return q|0;} "
    "if(op==='copySign')return "
    "y<0||(y===0&&1/y<0)?-Math.abs(x):Math.abs(x);if(op==='signum')return "
    "x>0?1:x<0?-1:x; "
    "if(op==='scalb'){if(x===0||!Number.isFinite(x))return x;if(y>2099)return "
    "x<0?-Infinity:Infinity;if(y< -2099)return "
    "x<0?-0:0;while(y>1023){x*=2**1023;y-=1023;}while(y< "
    "-1022){x*=2**-512;y+=512;}return x*2**y;} "
    "if(op==='getExponent')return $exponent(x,bits);if(op==='ulp')return "
    "$spacing(x,bits); "
    "if(op==='nextUp')return $nextJava(x,Infinity,bits);if(op==='nextDown')return "
    "$nextJava(x,-Infinity,bits);if(op==='nextAfter')return $nextJava(x,y,bits); "
    "if(op==='rint')return $roundEven(x);if(op==='round'){if(x!==x)return 0;const "
    "lo=Math.floor(x),v=x-lo>=0.5?lo+1:lo;return "
    "bits===32?$javaI32(v):Math.max(-9223372036854775808,Math.min(9223372036854775807,"
    "v));} "
    "if(op==='IEEEremainder'){if(!Number.isFinite(x)||y!==y||y===0)return "
    "NaN;if(!Number.isFinite(y)||x===0)return x;const "
    "d=Math.abs(y),r=Math.abs(x)%(2*d);const a=r%d;const "
    "n=a>d-a||(a===d-a&&r>=d)?a-d:a;return x<0?-n:n;} "
    "if(op==='toDegrees')return x*(180/Math.PI);if(op==='toRadians')return "
    "x*(Math.PI/180); "
    "if(op==='floor')return Math.floor(x); "
    "if(op==='ceil')return Math.ceil(x); "
    "if(op==='sqrt')return Math.sqrt(x); "
    "if(op==='cbrt')return Math.cbrt(x); "
    "if(op==='sin')return Math.sin(x); "
    "if(op==='cos')return Math.cos(x); "
    "if(op==='tan')return Math.tan(x); "
    "if(op==='acos')return Math.acos(x); "
    "if(op==='asin')return Math.asin(x); "
    "if(op==='atan')return Math.atan(x); "
    "if(op==='atan2')return Math.atan2(x,y); "
    "if(op==='hypot')return Math.hypot(x,y); "
    "if(op==='sinh')return Math.sinh(x); "
    "if(op==='cosh')return Math.cosh(x); "
    "if(op==='tanh')return Math.tanh(x); "
    "if(op==='pow')return Math.pow(x,y); "
    "if(op==='exp')return Math.exp(x); "
    "if(op==='expm1')return Math.expm1(x); "
    "if(op==='log')return Math.log(x); "
    "if(op==='log10')return Math.log10(x); "
    "if(op==='log1p')return Math.log1p(x); "
    "throw new Error('Unknown Java math operation');} ";
