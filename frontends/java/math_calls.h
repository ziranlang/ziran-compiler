static const char *java_bit_call(Java *j) {
  if (!token_is(&j->l, "java") && !token_is(&j->l, "Float") &&
      !token_is(&j->l, "Double")) {
    return NULL;
  }
  Lexer look;
  for (int f = 0; f < 2; f++) {
    const char *name = f ? "Float" : "Double";
    const char *op = sdk_call(j, format(j, "java.lang.%s", name), &look);
    if (!op && token_is(&j->l, name) && !lookup(j->declared_types, name)) {
      op = sdk_call(j, name, &look);
    }
    if (!op) {
      continue;
    }
    const char *kind = NULL;
    if (!strcmp(op, "toHexString")) {
      kind = "String";
    } else if (f) {
      if (!strcmp(op, "floatToIntBits") || !strcmp(op, "floatToRawIntBits")) {
        kind = "int";
      }
      if (!strcmp(op, "intBitsToFloat") || !strcmp(op, "float16ToFloat")) {
        kind = "float";
      }
      if (!strcmp(op, "floatToFloat16")) {
        kind = "short";
      }
    } else {
      if (!strcmp(op, "doubleToLongBits") || !strcmp(op, "doubleToRawLongBits")) {
        kind = "long";
      }
      if (!strcmp(op, "longBitsToDouble")) {
        kind = "double";
      }
    }
    if (!kind) {
      return NULL;
    }
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    j->math_calls = 1;
    j->numeric |= 3;
    write_word(j, "$javaBits");
    if (argument_list(j, format(j, "'%s',%s", op, f ? "true" : "false")) != 1) {
      error(j, "one numeric argument required");
    }
    return kind;
  }
  return NULL;
}

/* Numeric overloads are selected from the promoted Java operands. Keep each
 * argument in the emitted expression exactly once, including nested calls. */
static const char *java_math_call(Java *j) {
  const char *bits = java_bit_call(j);
  if (bits) {
    return bits;
  }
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
      {"multiplyHigh", 'h', 2},
      {"unsignedMultiplyHigh", 'h', 2},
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
  int single = 0, wide = 0, longs = 0;
  for (int k = 0; k < calls[i].arity; k++) {
    if (k) {
      expect(j, ",");
      write_word(j, ",");
    }
    size_t argument = j->length;
    const char *type = operation(j, 2);
    if (!strcmp(type, "long")) {
      longs |= 1 << k;
    }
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
  if (result == 'h' || (longs && (result == 'i' || result == 'n') && !single && !wide &&
                        strcmp(method, "toIntExact"))) {
    if (wide || single) {
      error(j, "integer math argument required");
    }
    j->math_calls = 1;
    j->numeric |= 3;
    wrap(j, at, format(j, "$mathLong('%s',", method), ")");
    if ((!(longs & 2) && (!strcmp(method, "floorMod") || !strcmp(method, "ceilMod"))) ||
        (!(longs & 6) && !strcmp(method, "clamp"))) {
      return "int";
    }
    return "long";
  }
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

/* Keep quotient adjustments and high products exact. Only convert back to
 * the frontend numeric representation after checking both ranges. */
static const char math_support[] =
    "function $exactLong(v:bigint):number{ "
    " if(v< -9223372036854775808n||v>9223372036854775807n)throw new "
    "Error('ArithmeticException'); "
    " if(v< -9007199254740991n||v>9007199254740991n)throw new Error('long outside "
    "exact numeric range');return Number(v); "
    "} "
    "function $mathLong(op:string,x:number,y:number=0,z:number=0):number{ "
    " if(!Number.isSafeInteger(x)||!Number.isSafeInteger(y)||!Number.isSafeInteger(z))"
    "throw new Error('long outside exact numeric range'); "
    " if(op==='abs'||op==='absExact')return Math.abs(x); "
    " if(op==='clamp'){if(y>z)throw new Error('IllegalArgumentException');return "
    "Math.min(z,Math.max(x,y));} "
    " if(op==='max')return Math.max(x,y);if(op==='min')return Math.min(x,y); "
    " const a=BigInt(x),b=BigInt(y); "
    " if(op==='multiplyHigh')return $exactLong((a*b)>>64n); "
    " if(op==='unsignedMultiplyHigh'){const mask=18446744073709551615n;const "
    "h=((a&mask)*(b&mask))>>64n;return "
    "$exactLong(h>9223372036854775807n?h-18446744073709551616n:h);} "
    " if(op==='negateExact')return $exactLong(-a); "
    " if(op==='incrementExact')return $exactLong(a+1n); "
    " if(op==='decrementExact')return $exactLong(a-1n); "
    " if(op==='multiplyExact')return $exactLong(a*b); "
    " if(op==='addExact')return $exactLong(a+b); "
    " if(op==='subtractExact')return $exactLong(a-b); "
    " if(b===0n)throw new Error('ArithmeticException'); "
    " const q=a/b,r=a%b;if(op==='divideExact'||r===0n)return "
    "op.endsWith('Mod')?0:$exactLong(q); "
    " const "
    "adjust=op.startsWith('ceil')?((a<0n)===(b<0n)?1n:0n):((a<0n)!==(b<0n)?-1n:0n); "
    " return $exactLong(op.endsWith('Mod')?r-adjust*b:q+adjust); "
    "} "
    "function $javaBits(op:string,single:boolean,x:number):any{ "
    " const d=new DataView(new ArrayBuffer(8)); "
    " if(op==='float16ToFloat'){d.setInt16(0,x);return d.getFloat16(0);} "
    " if(op==='floatToFloat16'){d.setFloat16(0,$javaF32(x));return d.getInt16(0);} "
    " if(op==='intBitsToFloat'){d.setInt32(0,x);return d.getFloat32(0);} "
    " if(op==='longBitsToDouble'){if(!Number.isSafeInteger(x))throw new Error('long "
    "outside exact numeric range');d.setBigInt64(0,BigInt(x));return d.getFloat64(0);} "
    " if(single)d.setFloat32(0,x);else d.setFloat64(0,x); "
    " if(op==='toHexString'){ "
    " if(single)x=d.getFloat32(0);if(x!==x)return 'NaN';const "
    "sign=x<0||x===0&&1/x<0?'-':'';if(!Number.isFinite(x))return "
    "sign+'Infinity';if(x===0)return sign+'0x0.0p0'; "
    " const bias=single?127:1023;const e=$exponent(x,single?32:64);const "
    "sub=e===-bias;const power=sub?1-bias:e;let "
    "mantissa=Math.abs(x)/2**power-(sub?0:1);let digits='';do{mantissa*=16;const "
    "digit=Math.floor(mantissa);digits+='0123456789abcdef'.charAt(digit);mantissa-="
    "digit;}while(mantissa>0);return sign+(sub?'0x0.':'0x1.')+digits+'p'+power;} "
    " if(single)return x!==x&&op==='floatToIntBits'?2143289344:d.getInt32(0); "
    " return "
    "$exactLong(x!==x&&op==='doubleToLongBits'?9221120237041090560n:d.getBigInt64(0)); "
    "} "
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
