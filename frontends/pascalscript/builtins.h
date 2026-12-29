/* Included after expression and variable lookup in parser.c. Keep arguments in
 * source order and pass each exactly once, including writable string cells. */
#define PS_BUILTIN_STATEMENT 1

enum {
  PS_COPY = 1,
  PS_POS = 2,
  PS_DELETE = 4,
  PS_INSERT = 8,
  PS_ROUND = 16,
  PS_SQR = 32,
  PS_PARSE_INT = 64,
  PS_CHR = 128,
  PS_ORD_CHAR = 256
};

static void builtin_helpers(Parser *p) {
  unsigned used = p->builtin_flags;
  /* Use the same Unicode scalar range as #decimal and #$hex literals. */
  if (used & PS_CHR) {
    emit(p, "function $chr(c:number):string{"
            "if(c<0||c>1114111)throw 'character code out of range';"
            "if(c>=55296&&c<=57343)throw 'invalid Unicode scalar';"
            "return String.fromCodePoint(c);}");
  }
  if (used & PS_ORD_CHAR) {
    emit(p, "function $ordChar(s:string):number{"
            "if(s.length===0)throw 'expected one character';"
            "const c=s.codePointAt(0) as number;"
            "if(String.fromCodePoint(c)!==s)throw 'expected one character';"
            "return c;}");
  }
  if (used & PS_COPY) {
    emit(p, "function $copy(s:string,i:number,n:number):string{"
            "if(n<=0)return '';const j=Math.max(i-1,0);return s.slice(j,j+n);}");
  }
  if (used & PS_POS) {
    emit(p, "function $pos(q:string,s:string):number{return "
            "q.length===0?0:s.indexOf(q)+1;}");
  }
  if (used & PS_DELETE) {
    emit(p, "function $delete(s:{v:string},i:number,n:number):void{"
            "if(i>0&&n>0&&i<=s.v.length)s.v=s.v.slice(0,i-1)+s.v.slice(i-1+n);}");
  }
  if (used & PS_INSERT) {
    emit(p, "function $insert(q:string,s:{v:string},i:number):void{"
            "const j=Math.max(i-1,0);s.v=s.v.slice(0,j)+q+s.v.slice(j);}");
  }
  if (used & PS_ROUND) {
    emit(p, "function $round(x:number):number{const a=Math.floor(x);const f=x-a;"
            "return f<0.5||(f===0.5&&a%2===0)?a:a+1;}");
  }
  if (used & PS_SQR) {
    emit(p, "function $sqr(x:number):number{return x*x;}");
  }
  if (used & PS_PARSE_INT) {
    /* Reject partial parses and overflow before the accumulator loses precision. */
    emit(p, "function $parseInt(s:string,d:number,strict:boolean):number{"
            "let i=0;while(i<s.length&&s.charCodeAt(i)<=32)i++;"
            "const neg=s.charAt(i)==='-';if(neg||s.charAt(i)==='+')i++;"
            "let base=10;if(s.charAt(i)==='$'){base=16;i++;}"
            "else if(s.slice(i,i+2).toLowerCase()==='0x'){base=16;i+=2;}"
            "let v=0;const first=i;while(i<s.length){const c=s.charCodeAt(i);"
            "const digit=c>=48&&c<=57?c-48:c>=65&&c<=70?c-55:c>=97&&c<=102?c-87:16;"
            "if(digit>=base)break;v=v*base+digit;if(v>(neg?2147483648:2147483647))"
            "break;i++;}"
            "if(i===first||i!==s.length){if(strict)throw 'invalid integer';return d;}"
            "return neg?-v:v;}");
  }
}

/* i integer, n numeric, s string, v writable string, o ordinal, a array or string.
 * A null result promotes numeric arguments, preserving Integer when possible. */
typedef struct {
  Text name, signature;
  Kind *result;
  Text pattern;
  unsigned helper;
} PsBuiltin;

static const PsBuiltin ps_builtins[] = {
    {"copy", "sii", &string, "$copy(%s,%s,%s)", PS_COPY},
    {"pos", "ss", &integer, "$pos(%s,%s)", PS_POS},
    {"delete", "vii", &nothing, "$delete(%s,%s,%s)", PS_DELETE},
    {"insert", "svi", &nothing, "$insert(%s,%s,%s)", PS_INSERT},
    {"trim", "s", &string, "(%s).trim()", 0},
    {"uppercase", "s", &string, "(%s).toUpperCase()", 0},
    {"lowercase", "s", &string, "(%s).toLowerCase()", 0},
    {"length", "a", &integer, "(%s).length", 0},
    {"low", "a", &integer, NULL, 0},
    {"high", "a", &integer, NULL, 0},
    {"inttostr", "i", &string, "String(%s)", 0},
    {"floattostr", "n", &string, "String(%s)", 0},
    {"strtoint", "s", &integer, "$parseInt(%s,0,true)", PS_PARSE_INT},
    {"strtointdef", "si", &integer, "$parseInt(%s,%s,false)", PS_PARSE_INT},
    {"chr", "i", &string, "$chr(%s)", PS_CHR},
    {"ord", "o", &integer, "(%s)", 0},
    {"integer", "o", &integer, "((%s)|0)", 0},
    {"byte", "o", &integer, "((%s)&255)", 0},
    {"word", "o", &integer, "((%s)&65535)", 0},
    {"boolean", "o", &boolean, "((%s)!==0)", 0},
    {"single", "n", &real, "Math.fround(%s)", 0},
    {"double", "n", &real, "(%s)", 0},
    {"real", "n", &real, "(%s)", 0},
    {"round", "n", &integer, "$round(%s)", PS_ROUND},
    {"trunc", "n", &integer, "Math.trunc(%s)", 0},
    {"abs", "n", NULL, "Math.abs(%s)", 0},
    {"sqr", "n", NULL, "$sqr(%s)", PS_SQR},
    {"sqrt", "n", &real, "Math.sqrt(%s)", 0},
    {"power", "nn", &real, "Math.pow(%s,%s)", 0},
    {"sin", "n", &real, "Math.sin(%s)", 0},
    {"cos", "n", &real, "Math.cos(%s)", 0},
    {"min", "nn", NULL, "Math.min(%s,%s)", 0},
    {"max", "nn", NULL, "Math.max(%s,%s)", 0},
};

static Value builtin_call(Parser *p, const PsBuiltin *fn) {
  Text args[3] = {0};
  Kind *result = fn->result, *first = NULL;
  need(p, "(");
  for (size_t i = 0; fn->signature[i]; i++) {
    if (i && !take(p, ",")) {
      fail(p, fmt(p, "missing argument to %s", fn->name));
    }
    if (at(p, ")")) {
      fail(p, fmt(p, "missing argument to %s", fn->name));
    }
    Value x = expression(p, 1);
    if (!i) {
      first = x.type;
    }
    if (!fn->result && (!result || x.type == &real)) {
      result = x.type;
    }
    args[i] = x.code;
    switch (fn->signature[i]) {
    case 'i':
      check(p, &integer, x.type);
      break;
    case 's':
      check(p, &string, x.type);
      break;
    case 'v':
      check(p, &string, x.type);
      if (!x.box) {
        fail(p, "expected writable string variable");
      }
      args[i] = x.box;
      break;
    case 'n':
      if (!numeric(x.type)) {
        fail(p, fmt(p, "expected numeric argument to %s", fn->name));
      }
      break;
    case 'a':
      if (x.type != &string && !x.type->element) {
        fail(p, "expected string or array");
      }
      break;
    case 'o':
      if (x.type == &string && eq(fn->name, "ord")) {
        /* Char and String share a frontend type. Check the scalar count at runtime. */
        p->builtin_flags |= PS_ORD_CHAR;
        args[i] = fmt(p, "$ordChar(%s)", x.code);
      } else if (x.type == &boolean) {
        args[i] = fmt(p, "((%s)?1:0)", x.code);
      } else {
        check(p, &integer, x.type);
      }
      break;
    }
  }
  if (at(p, ",")) {
    fail(p, fmt(p, "too many arguments to %s", fn->name));
  }
  need(p, ")");
  if (!fn->pattern) {
    int low = first == &string ? 1 : first->low;
    if (eq(fn->name, "low")) {
      return value(&integer, fmt(p, "%d", low));
    }
    if (first != &string && first->count >= 0) {
      return value(&integer, fmt(p, "%d", low + first->count - 1));
    }
    return value(&integer, fmt(p, "((%s).length+%d-1)", args[0], low));
  }
  p->builtin_flags |= fn->helper;
  return value(result, fmt(p, fn->pattern, args[0], args[1], args[2]));
}

static const PsBuiltin *builtin_find(Text n) {
  for (size_t i = 0; i < sizeof ps_builtins / sizeof *ps_builtins; i++) {
    if (eq(n, ps_builtins[i].name)) {
      return &ps_builtins[i];
    }
  }
  return NULL;
}

static Value builtin(Parser *p, Text n) {
  const PsBuiltin *fn = builtin_find(n);
  if (!fn) {
    fail(p, fmt(p, "unknown function %s", n));
  }
  if (fn->result == &nothing) {
    fail(p, "procedure has no result");
  }
  return builtin_call(p, fn);
}

static int builtin_statement(Parser *p, Text n) {
  const PsBuiltin *fn = builtin_find(n);
  if (!fn || fn->result != &nothing) {
    return 0;
  }
  Value v = builtin_call(p, fn);
  emit(p, fmt(p, "%s;", v.code));
  return 1;
}
