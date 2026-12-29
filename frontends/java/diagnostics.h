/* Exception classes with diagnostic fields in addition to message and cause. */
static const char *diagnostic_arities(const char *owner) {
  static const struct {
    const char *name, *arities;
  } types[] = {
      {"java.awt.print.PrinterIOException", "1"},
      {"java.util.regex.PatternSyntaxException", "3"},
      {"javax.script.ScriptException", "134"},
      {"javax.swing.text.BadLocationException", "2"},
      {"javax.swing.text.ChangedCharSetException", "2"},
      {"org.w3c.dom.DOMException", "2"},
      {"org.w3c.dom.events.EventException", "2"},
      {"org.w3c.dom.ls.LSException", "2"},
      {"org.w3c.dom.ranges.RangeException", "2"},
      {"org.w3c.dom.xpath.XPathException", "2"},
      {"com.sun.tools.attach.AgentInitializationException", "012"},
      {"com.sun.jdi.InternalException", "012"},
      {"com.sun.jdi.ClassNotLoadedException", "12"},
  };

  if (!strstr(owner, "Exception")) {
    return NULL;
  }
  for (size_t i = 0; i < sizeof types / sizeof *types; i++) {
    if (!strcmp(owner, types[i].name)) {
      return types[i].arities;
    }
  }
  return NULL;
}

static const char diagnostic_support[] =
    "class $Diagnostic extends $JavaThrowable {"
    "  args:any[];code:number=0;"
    "  constructor(name:string,...a:any[]){super(name,null,null,false);"
    "    this.args=a;const x=a[0];const y=a[1];const n=a.length;"
    "    if(name==='javax.script.ScriptException'){"
    "      if(x instanceof "
    "$JavaThrowable){this.initCause(x);this.message=x.toString();}"
    "      else this.message=x;"
    "      if(this.getFileName()!==null){this.message+=' in '+y;"
    "        if(this.getLineNumber()!==-1)this.message+=' at line number '+a[2];"
    "        if(this.getColumnNumber()!==-1)this.message+=' at column number '+a[3];}}"
    "    else if(name==='java.util.regex.PatternSyntaxException'){"
    "      const at=a[2];this.message=String(x)+(at<0?'':' near index '+at)+'\\n'+y;"
    "      if(at>=0&&y!==null&&at<y.length){let marker='\\n';"
    "        for(let i=0;i<at;i++)marker+=y.charCodeAt(i)===9?'\\t':' ';"
    "        this.message+=marker+'^';}}"
    "    else if(name==='java.awt.print.PrinterIOException')this.initCause(x);"
    "    else if(name==='javax.swing.text.BadLocationException')this.message=x;"
    "    else "
    "if(name==='com.sun.jdi.ClassNotLoadedException'){if(n===2)this.message=y;}"
    "    else "
    "if(name==='com.sun.jdi.InternalException'||name==='com.sun.tools.attach."
    "AgentInitializationException'){"
    "      if(typeof x==='number')this.code=x;else if(n>0)this.message=x;"
    "      if(n===2)this.code=y;}"
    "    else if(name.startsWith('org.w3c.dom.')){this.code=x;this.message=y;}}"
    "  getFileName():any{return this.args.length>1?this.args[1]:null;}"
    "  getLineNumber():number{return this.args.length>2?this.args[2]:-1;}"
    "  getColumnNumber():number{return this.args.length>3?this.args[3]:-1;}"
    "  getIndex():number{return this.args[2];}getPattern():string{return this.args[1];}"
    "  getDescription():string{return this.args[0];}"
    "  getCharSetSpec():string{return this.args[0];}keyEqualsCharSet():boolean{return "
    "this.args[1];}"
    "  offsetRequested():number{return this.args[1];}getIOException():any{return "
    "this.cause;}"
    "  returnValue():number{return this.code;}errorCode():number{return this.code;}"
    "  className():string{return this.args[0];}"
    "} ";
