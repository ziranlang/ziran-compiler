/* A hit names the edge of one UTF-16 code unit. The other edge at the
 * same insertion offset belongs to the adjacent code unit. */
static const char *text_hit_call(Java *j) {
  Lexer look;
  const char *owner = "java.awt.font.TextHitInfo";
  const char *method = sdk_call(j, owner, &look);
  if (!method || (strcmp(method, "leading") && strcmp(method, "trailing") &&
                  strcmp(method, "beforeOffset") && strcmp(method, "afterOffset"))) {
    return NULL;
  }
  while (j->l.token.start < look.token.start) {
    next(j);
  }
  j->text_hits = 1;
  write_word(j, "new $TextHit");
  int leading = !strcmp(method, "leading") || !strcmp(method, "afterOffset");
  const char *flags = leading                           ? "true,0"
                      : !strcmp(method, "beforeOffset") ? "false,-1"
                                                        : "false,0";
  if (argument_list(j, flags) != 1) {
    error(j, "expected one text offset");
  }
  return owner;
}

static const char text_hit_support[] =
    "class $TextHit {leading:boolean;index:number;"
    "constructor(leading:boolean,delta:number,index:number){this.leading=leading;this."
    "index=(index+delta)|0;}"
    "getCharIndex():number{return this.index;}isLeadingEdge():boolean{return "
    "this.leading;}"
    "getInsertionIndex():number{return this.leading?this.index:(this.index+1)|0;}"
    "getOffsetHit(delta:number):$TextHit{return new "
    "$TextHit(this.leading,delta,this.index);}"
    "getOtherHit():$TextHit{return new "
    "$TextHit(!this.leading,this.leading?-1:1,this.index);}"
    "hashCode():number{return this.index;}equals(other:any):boolean{return other "
    "instanceof $TextHit&&this.index===other.index&&this.leading===other.leading;}"
    "toString():string{return 'TextHitInfo['+this.index+(this.leading?'L]':'T]');}} ";
