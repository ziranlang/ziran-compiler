/* Swing multiplexing UIs keep a protected Vector. Queries must call every
 * delegate, even when the primary returns false or null. Look up each element
 * at the time of invocation, since callbacks can change the live vector. */
#define MULTI_COMMAND(name, params, args)                                              \
  #name "(" params                                                                     \
        "):void{for(let i=0;i<this.uis.size();i++)this.uis.elementAt(i)." #name        \
        "(" args ");} "
#define MULTI_QUERY(name, params, args, result)                                        \
  #name "(" params "):" result                                                         \
        "{if(!this.uis.size())throw new Error('ArrayIndexOutOfBoundsException');"      \
        "const first=this.uis.elementAt(0)." #name "(" args ");"                       \
        "for(let i=1;i<this.uis.size();i++)this.uis.elementAt(i)." #name "(" args      \
        ");return first;} "
#define MULTI_METHODS                                                                  \
  MULTI_COMMAND(installUI, "c:any", "c")                                               \
  MULTI_COMMAND(uninstallUI, "c:any", "c")                                             \
  MULTI_COMMAND(paint, "g:any,c:any", "g,c")                                           \
  MULTI_COMMAND(update, "g:any,c:any", "g,c")                                          \
  MULTI_QUERY(contains, "c:any,x:number,y:number", "c,x,y", "boolean")                 \
  MULTI_QUERY(getAccessibleChild, "c:any,iChild:number", "c,iChild", "any")            \
  MULTI_QUERY(getAccessibleChildrenCount, "c:any", "c", "number")                      \
  MULTI_QUERY(getMinimumSize, "c:any", "c", "any")                                     \
  MULTI_QUERY(getMaximumSize, "c:any", "c", "any")                                     \
  MULTI_QUERY(getPreferredSize, "c:any", "c", "any")

static const char swing_multi_support[] =
    "class $MultiUIDelegate extends $UIDelegate { "
    "uis=new $Sequence('Vector');constructor(cls:any=null){super(cls);} "
    "getUIs():any{return this.uis.size()?this.uis.toArray():null;} " MULTI_METHODS "} ";
#undef MULTI_METHODS
#undef MULTI_COMMAND
#undef MULTI_QUERY
