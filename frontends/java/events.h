static const char *awt_multicast_call(Java *j) {
  Lexer look;
  const char *method = sdk_call(j, "java.awt.AWTEventMulticaster", &look);
  if (!method) {
    return NULL;
  }
  const char *fn;
  if (!strcmp(method, "add") || !strcmp(method, "addInternal")) {
    fn = "$awtAdd";
  } else if (!strcmp(method, "remove") || !strcmp(method, "removeInternal")) {
    fn = "$awtRemove";
  } else if (!strcmp(method, "getListeners")) {
    fn = "$awtListeners";
  } else {
    return NULL;
  }
  while (j->l.token.start < look.token.start) {
    next(j);
  }
  j->awt_multicast = 1;
  write_word(j, fn);
  if (argument_list(j, NULL) != 2) {
    error(j, "expected two AWT multicast arguments");
  }
  return !strcmp(method, "getListeners") ? "java.util.EventListener[]"
                                         : "java.util.EventListener";
}

/* Store the source by identity. Mouse coordinates are relative to the current
 * source, while screen coordinates are fixed at construction. */
static const char *event_constructor(Java *j, const char *owner, Lexer look) {
  if (!token_is(&look, "(")) {
    return NULL;
  }

  const char *bean = bean_type(owner);
  if (bean && strcmp(owner, "java.beans.PropertyEditor")) {
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    j->events = 1;
    write_word(j, format(j, "new %s", bean));
    arguments(j);
    return owner;
  }
  const char *types[] = {"java.util.EventObject",
                         "java.beans.PropertyChangeEvent",
                         "java.beans.IndexedPropertyChangeEvent",
                         "javax.swing.event.ChangeEvent",
                         "javax.swing.event.MenuEvent",
                         "javax.swing.event.PopupMenuEvent",
                         "javax.swing.event.ListDataEvent",
                         "javax.swing.event.ListSelectionEvent",
                         "javax.swing.event.AncestorEvent",
                         "java.awt.event.ActionEvent",
                         "java.awt.event.AdjustmentEvent",
                         "java.awt.event.ComponentEvent",
                         "java.awt.event.ContainerEvent",
                         "java.awt.event.ItemEvent",
                         "java.awt.event.TextEvent",
                         "java.awt.event.InputMethodEvent",
                         "java.awt.event.FocusEvent",
                         "java.awt.event.HierarchyEvent",
                         "java.awt.event.KeyEvent",
                         "java.awt.event.MouseEvent",
                         "java.awt.event.MouseWheelEvent",
                         NULL};
  for (int i = 0; types[i]; i++) {
    if (strcmp(owner, types[i])) {
      continue;
    }
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    j->events = 1;
    const char *cause =
        !strcmp(owner, "java.awt.event.FocusEvent")
            ? sdk_enum_member(j, "java.awt.event.FocusEvent.Cause", "UNKNOWN")
            : "null";
    const char *event = !strcmp(owner, "java.awt.event.TextEvent") ? "new $TextEvent"
                        : !strcmp(owner, "java.awt.event.InputMethodEvent")
                            ? "new $InputMethodEvent"
                            : "new $JavaEvent";
    write_word(j, event);
    argument_list(j, format(j, "'%s',%s", strrchr(owner, '.') + 1, cause));
    return owner;
  }
  return NULL;
}

static const char event_support[] =
    "class $BoundListener { "
    "name:any;target:any;constructor(name:any,target:any){this.name=name;this.target="
    "target;} "
    "getListener(){return this.target;}getPropertyName(){return "
    "this.name;}propertyChange(e:any){this.target.propertyChange(e);}} "
    "class $BeanChanges { "
    "source:any;all:any[]=[];named=new Map<string,any[]>(); "
    "constructor(s:any){if(s===null)throw new "
    "Error('NullPointerException');this.source=s;} "
    "change(add:boolean,args:any[]){let key:any=null;let "
    "f=args[0];if(args.length===2){key=f;f=args[1];if(key===null)return;}else if(f "
    "instanceof $BoundListener){key=f.name;if(key===null)return;} "
    "while(f instanceof $BoundListener)f=f.target;if(f===null)return;let "
    "list:any=this.all;if(key!==null){if(!this.named.has(key)){if(!add)return;this."
    "named.set(key,[]);}list=this.named.get(key);} "
    "if(add)list.push(f);else{const "
    "i=list.indexOf(f);if(i>=0)list.splice(i,1);if(!list.length&&key!==null)this.named."
    "delete(key);}} "
    "addPropertyChangeListener(...a:any[]){this.change(true,a);}"
    "removePropertyChangeListener(...a:any[]){this.change(false,a);} "
    "getPropertyChangeListeners(...a:any[]):any[]{if(a.length){const "
    "list=this.named.get(a[0]);return list?list.slice():[];}const "
    "result=this.all.slice();this.named.forEach((list:any[],key:string)=>{for(let "
    "i=0;i<list.length;i++)result.push(new $BoundListener(key,list[i]));});return "
    "result;} "
    "hasListeners(key:any){return this.all.length>0||this.named.has(key);} "
    "firePropertyChange(...a:any[]){const e=a.length===1?a[0]:new "
    "$JavaEvent('PropertyChangeEvent',null,this.source,a[0],a[1],a[2]);const "
    "old=e.getOldValue();const "
    "v=e.getNewValue();if(old!==null&&v!==null&&(old===v||(typeof "
    "old.equals==='function'&&old.equals(v))))return; "
    "const "
    "listeners=this.all.concat(this.getPropertyChangeListeners(e.getPropertyName()));"
    "for(let i=0;i<listeners.length;i++)listeners[i].propertyChange(e);} "
    "fireIndexedPropertyChange(key:string,i:number,old:any,v:any){this."
    "firePropertyChange(new "
    "$JavaEvent('IndexedPropertyChangeEvent',null,this.source,key,old,v,i));}} "
    "class $BeanEditor { "
    "value:any=null;changes:any;constructor(...a:any[]){this.changes=new "
    "$BeanChanges(a.length?a[0]:this);} "
    "getSource():any{return "
    "this.changes.source;}setSource(v:any){this.changes.source=v;}getValue():any{"
    "return this.value;}setValue(v:any){this.value=v;this.firePropertyChange();} "
    "getAsText():any{return "
    "this.value===null?null:String(this.value);}setAsText(v:string){if(typeof "
    "this.value!=='string')throw new "
    "Error('IllegalArgumentException');this.setValue(v);} "
    "addPropertyChangeListener(f:any){this.changes.addPropertyChangeListener(f);}"
    "removePropertyChangeListener(f:any){this.changes.removePropertyChangeListener(f);}"
    "firePropertyChange(){this.changes.firePropertyChange(null,null,null);} "
    "getJavaInitializationString(){return \"???\";}getCustomEditor():any{return "
    "null;}getTags():any{return null;}isPaintable(){return "
    "false;}supportsCustomEditor(){return false;}} "
    "class $JavaEvent { "
    "k:string;a:any[];prop:any;used:boolean;when:number;mod:number;x:number;y:number;"
    "sx:number;sy:number;button:number;clicks:number;popup:boolean;wheel:number;cause:"
    "any; "
    "constructor(k:string,c:any,...a:any[]){if(a[0]==null)throw new "
    "Error('IllegalArgumentException');this.k=k;this.a=a;this.prop=null;this.used="
    "false;this.cause=c;this.when=0;this.mod=0;this.x=0;this.y=0;this.sx=0;this.sy=0;"
    "this.clicks=0;this.button=0;this.wheel=0;this.popup=false; "
    "if(k==='ActionEvent'){this.when=a.length===5?a[3]:0;this.mod=a.length>=4?a[a."
    "length-1]:0;} "
    "if(k==='FocusEvent'&&a.length===5)this.cause=a[4]; "
    "if(k==='KeyEvent'||k==='MouseEvent'||k==='MouseWheelEvent'){this.when=a[2];this."
    "setModifiers(a[3]);} "
    "if(k==='MouseEvent'||k==='MouseWheelEvent'){this.x=a[4];this.y=a[5];const "
    "absolute=k==='MouseEvent'?a.length===11:a.length>=13;if(absolute){this.sx=a[6];"
    "this.sy=a[7];}const "
    "i=absolute?8:6;this.clicks=a[i];this.popup=a[i+1];if(k==='MouseEvent'&&a.length>i+"
    "2)this.button=a[i+2];this.wheel=i+2;}} "
    "getSource():any{return "
    "this.a[0];}setSource(v:any):void{this.a[0]=v;}getID():number{return this.a[1];} "
    "getPropertyName():string{return this.a[1];}getOldValue():any{return "
    "this.a[2];}getNewValue():any{return this.a[3];}getIndex():number{return "
    "this.a[4];}getPropagationId():any{return "
    "this.prop;}setPropagationId(v:any):void{this.prop=v;} "
    "getType():number{return this.a[1];}getIndex0():number{return "
    "this.a[2]<this.a[3]?this.a[2]:this.a[3];}getIndex1():number{return "
    "this.a[2]>this.a[3]?this.a[2]:this.a[3];} "
    "getFirstIndex():number{return this.a[1];}getLastIndex():number{return "
    "this.a[2];}getValueIsAdjusting():boolean{return "
    "this.k==='AdjustmentEvent'?this.a.length>4&&this.a[4]:this.a[3];} "
    "getAncestor():any{return this.a[2];}getAncestorParent():any{return "
    "this.a[3];}getComponent():any{return this.a[0];}getContainer():any{return "
    "this.a[0];}getChild():any{return this.a[2];} "
    "getActionCommand():string{return this.a[2];}getWhen():number{return "
    "this.when;}getModifiers():number{return "
    "this.k==='ActionEvent'?this.mod:this.mod&63;}getModifiersEx():number{return "
    "this.mod&~63;} "
    "getAdjustable():any{return this.a[0];}getAdjustmentType():number{return "
    "this.a[2];}getValue():number{return this.a[3];} "
    "getItem():any{return this.a[2];}getItemSelectable():any{return "
    "this.a[0];}getStateChange():number{return this.a[3];} "
    "getCause():any{return this.cause;}isTemporary():boolean{return "
    "this.a.length>=3&&this.a[2];}getOppositeComponent():any{return "
    "this.a.length>=4?this.a[3]:null;} "
    "getChanged():any{return this.a[2];}getChangedParent():any{return "
    "this.a[3];}getChangeFlags():number{return this.a.length>=5?this.a[4]:0;} "
    "setModifiers(m:number):void{const bits=[64,128,256,512,1024,8192];for(let "
    "i=0;i<6;i++){const b=1<<i;if(m&b)m|=bits[i];if(m&bits[i])m|=b;}this.mod=m;} "
    "isControlDown():boolean{return (this.mod&128)!==0;}isShiftDown():boolean{return "
    "(this.mod&64)!==0;}isAltDown():boolean{return "
    "(this.mod&512)!==0;}isMetaDown():boolean{return "
    "(this.mod&256)!==0;}isAltGraphDown():boolean{return (this.mod&8192)!==0;} "
    "consume():void{this.used=true;}isConsumed():boolean{return this.used;} "
    "getKeyCode():number{return this.a[4];}getKeyChar():number{return "
    "this.a.length>5?this.a[5]:this.a[4]&65535;}getKeyLocation():number{return "
    "this.a.length>6?this.a[6]:0;} "
    "getExtendedKeyCode():number{return "
    "0;}setKeyCode(v:number):void{this.a[4]=v;}setKeyChar(v:number):void{this.a[5]=v;} "
    "isActionKey():boolean{const n=this.getKeyCode();return "
    "(n>=112&&n<=123)||(n>=61440&&n<=61451)||(n>=33&&n<=40)||(n>=224&&n<=227)||[19,20,"
    "144,145,154,155,156,157,240,241,242,243,244,245,256,257,258,259,260,261,262,263,"
    "65480,65481,65482,65483,65485,65487,65488,65489].indexOf(n)>=0;} "
    "getX():number{return this.x;}getY():number{return "
    "this.y;}getXOnScreen():number{return this.sx;}getYOnScreen():number{return "
    "this.sy;} "
    "getPoint():any{return {x:this.x,y:this.y};}getLocationOnScreen():any{return "
    "{x:this.sx,y:this.sy};}translatePoint(dx:number,dy:number):void{this.x=(this.x+dx)"
    "|0;this.y=(this.y+dy)|0;} "
    "getClickCount():number{return this.clicks;}getButton():number{return "
    "this.button;}isPopupTrigger():boolean{return this.popup;} "
    "getScrollType():number{return this.a[this.wheel];}getScrollAmount():number{return "
    "this.a[this.wheel+1];}getWheelRotation():number{return "
    "this.a[this.wheel+2];}getUnitsToScroll():number{return "
    "(this.getScrollAmount()*this.getWheelRotation())|0;}getPreciseWheelRotation():"
    "number{return "
    "this.a.length>this.wheel+3?this.a[this.wheel+3]:this.getWheelRotation();} "
    "toString():string{if(this.k==='ListDataEvent')return "
    "'javax.swing.event.ListDataEvent[type='+this.getType()+',index0='+this.getIndex0()"
    "+',index1='+this.getIndex1()+']';if(this.k==='ListSelectionEvent')return "
    "'javax.swing.event.ListSelectionEvent[ source='+this.a[0]+' firstIndex= "
    "'+this.a[1]+' lastIndex= '+this.a[2]+' isAdjusting= '+this.a[3]+' "
    "]';if(this.k==='PropertyChangeEvent')return "
    "'java.beans.PropertyChangeEvent[propertyName='+this.a[1]+'; "
    "oldValue='+this.a[2]+'; newValue='+this.a[3]+'; propagationId='+this.prop+'; "
    "source='+this.a[0]+']';return 'java.util.EventObject[source='+this.a[0]+']';} "
    "} "
#include "input_method.h"
#include "bean_values.h"
    ;
