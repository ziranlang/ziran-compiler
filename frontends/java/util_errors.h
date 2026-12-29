/* java.util exceptions with state beyond the usual message and cause. */
static int util_error_arity(const char *owner) {
  if (strncmp(owner, "java.util.", 10)) {
    return -1;
  }
  owner += 10;
  static const char *const unary[] = {
      "DuplicateFormatFlagsException",    "IllegalFormatCodePointException",
      "IllegalFormatFlagsException",      "IllegalFormatPrecisionException",
      "IllegalFormatWidthException",      "InvalidPropertiesFormatException",
      "MissingFormatArgumentException",   "MissingFormatWidthException",
      "UnknownFormatConversionException", "UnknownFormatFlagsException"};
  for (size_t i = 0; i < sizeof unary / sizeof *unary; i++) {
    if (!strcmp(owner, unary[i])) {
      return 1;
    }
  }
  if (!strcmp(owner, "FormatFlagsConversionMismatchException") ||
      !strcmp(owner, "IllegalFormatConversionException") ||
      !strcmp(owner, "IllformedLocaleException")) {
    return 2;
  }
  return !strcmp(owner, "MissingResourceException") ? 3 : -1;
}

static const char util_error_support[] =
    "class $UtilError extends $JavaThrowable {"
    "detail:any[];"
    "constructor(kind:string,...args:any[]){super('java.util.'+kind,null,null);"
    "this.detail=args;const x=args[0];const y=args[1];"
    "if(kind==='InvalidPropertiesFormatException'){"
    "if(x instanceof $JavaThrowable){this.message=x.toString();this.cause=x;}"
    "else this.message=x;}"
    "else if(kind==='MissingResourceException'){this.message=x;}"
    "else if(kind==='IllformedLocaleException'){if(args.length>0)this.message=x;"
    "if(args.length===2)this.message=String(x)+(y<0?'':' [at index '+y+']');}"
    "else if(x===null||y===null)throw new Error('NullPointerException');"
    "else "
    "if(kind==='DuplicateFormatFlagsException'||kind==='IllegalFormatFlagsException')"
    "this.message=\"Flags = '\"+x+\"'\";"
    "else if(kind==='UnknownFormatFlagsException')this.message='Flags = '+x;"
    "else if(kind==='FormatFlagsConversionMismatchException')"
    "this.message='Conversion = '+String.fromCharCode(y)+', Flags = '+x;"
    "else if(kind==='IllegalFormatConversionException')"
    "this.message=String.fromCharCode(x)+' != '+y.getName();"
    "else if(kind==='UnknownFormatConversionException')"
    "this.message=\"Conversion = '\"+x+\"'\";"
    "else if(kind==='MissingFormatArgumentException')"
    "this.message=\"Format specifier '\"+x+\"'\";"
    "else if(kind==='IllegalFormatCodePointException'){let h='';let n=x;"
    "do{h='0123456789abcdef'.charAt(n&15)+h;n=n>>>4;}while(n!==0);"
    "this.message='Code point = 0x'+h;}"
    "else this.message=String(x);}"
    "getFlags():string{return this.detail[0];}"
    "getConversion():any{return "
    "this.typeName==='java.util.FormatFlagsConversionMismatchException'?this.detail[1]:"
    "this.detail[0];}"
    "getArgumentClass():any{return this.detail[1];}"
    "getCodePoint():number{return this.detail[0];}"
    "getPrecision():number{return this.detail[0];}"
    "getWidth():number{return this.detail[0];}"
    "getFormatSpecifier():string{return this.detail[0];}"
    "getClassName():string{return this.detail[1];}"
    "getKey():string{return this.detail[2];}"
    "getErrorIndex():number{return this.detail.length===2?this.detail[1]:-1;}"
    "}";
