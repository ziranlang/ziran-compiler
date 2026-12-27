/* SAM signatures for java.util.function. Generic argument names here have
 * already passed through mapped_type, which normalizes String to string. */
typedef struct {
  const char *name, *method, *result, *a, *b;
} JavaFn;

static const JavaFn java_functions[] = {
    {"Comparator", "compare", "int", "$0", "$0"},
    {"BooleanSupplier", "getAsBoolean", "boolean", NULL, NULL},
    {"BiConsumer", "accept", "void", "$0", "$1"},
    {"BiPredicate", "test", "boolean", "$0", "$1"},
    {"BiFunction", "apply", "$2", "$0", "$1"},
    {"Function", "apply", "$1", "$0", NULL},
    {"IntSupplier", "getAsInt", "int", NULL, NULL},
    {"IntBinaryOperator", "applyAsInt", "int", "int", "int"},
    {"IntUnaryOperator", "applyAsInt", "int", "int", NULL},
    {"IntConsumer", "accept", "void", "int", NULL},
    {"IntPredicate", "test", "boolean", "int", NULL},
    {"ObjIntConsumer", "accept", "void", "$0", "int"},
    {"IntFunction", "apply", "$0", "int", NULL},
    {"ToIntBiFunction", "applyAsInt", "int", "$0", "$1"},
    {"LongToIntFunction", "applyAsInt", "int", "long", NULL},
    {"DoubleToIntFunction", "applyAsInt", "int", "double", NULL},
    {"ToIntFunction", "applyAsInt", "int", "$0", NULL},
    {"DoubleSupplier", "getAsDouble", "double", NULL, NULL},
    {"DoubleBinaryOperator", "applyAsDouble", "double", "double", "double"},
    {"DoubleUnaryOperator", "applyAsDouble", "double", "double", NULL},
    {"DoubleConsumer", "accept", "void", "double", NULL},
    {"DoublePredicate", "test", "boolean", "double", NULL},
    {"ObjDoubleConsumer", "accept", "void", "$0", "double"},
    {"DoubleFunction", "apply", "$0", "double", NULL},
    {"ToDoubleBiFunction", "applyAsDouble", "double", "$0", "$1"},
    {"IntToDoubleFunction", "applyAsDouble", "double", "int", NULL},
    {"LongToDoubleFunction", "applyAsDouble", "double", "long", NULL},
    {"ToDoubleFunction", "applyAsDouble", "double", "$0", NULL},
    {"LongSupplier", "getAsLong", "long", NULL, NULL},
    {"LongBinaryOperator", "applyAsLong", "long", "long", "long"},
    {"LongUnaryOperator", "applyAsLong", "long", "long", NULL},
    {"LongConsumer", "accept", "void", "long", NULL},
    {"LongPredicate", "test", "boolean", "long", NULL},
    {"ObjLongConsumer", "accept", "void", "$0", "long"},
    {"LongFunction", "apply", "$0", "long", NULL},
    {"ToLongBiFunction", "applyAsLong", "long", "$0", "$1"},
    {"IntToLongFunction", "applyAsLong", "long", "int", NULL},
    {"DoubleToLongFunction", "applyAsLong", "long", "double", NULL},
    {"ToLongFunction", "applyAsLong", "long", "$0", NULL},
    {"Supplier", "get", "$0", NULL, NULL},
    {"BinaryOperator", "apply", "$0", "$0", "$0"},
    {"UnaryOperator", "apply", "$0", "$0", NULL},
    {"Consumer", "accept", "void", "$0", NULL},
    {"Predicate", "test", "boolean", "$0", NULL},
};

static const char *bean_interface(const char *owner) {
  if (!strcmp(owner, "java.beans.beancontext.BeanContextMembershipListener")) {
    return "$MembershipListener";
  }
  if (!strcmp(owner, "java.beans.beancontext.BeanContextServicesListener")) {
    return "$ServicesListener";
  }
  if (!strcmp(owner, "java.beans.beancontext.BeanContextServiceProvider")) {
    return "$ServiceProvider";
  }
  return NULL;
}

static const char *bean_values_type(const char *owner) {
  const char *interface = bean_interface(owner);
  if (interface) {
    return interface;
  }

  static const struct {
    const char *owner, *target;
  } types[] = {
      {"java.beans.FeatureDescriptor", "$FeatureDescriptor"},
      {"java.beans.ParameterDescriptor", "$FeatureDescriptor"},
      {"java.beans.BeanDescriptor", "$BeanDescriptor"},
      {"java.beans.SimpleBeanInfo", "$SimpleBeanInfo"},
      {"java.beans.BeanInfo", "$SimpleBeanInfo"},
      {"java.beans.MethodDescriptor", "$BeanMethod"},
      {"java.beans.PropertyDescriptor", "$BeanProperty"},
      {"java.beans.IndexedPropertyDescriptor", "$IndexedBeanProperty"},
      {"java.beans.EventSetDescriptor", "$BeanEventSet"},
      {"java.beans.PropertyVetoException", "$PropertyVeto"},
      {"java.beans.VetoableChangeListenerProxy", "$VetoProxy"},
      {"java.beans.VetoableChangeSupport", "$VetoSupport"},
      {"java.beans.DesignMode", "$BeanContext"},
      {"java.beans.Visibility", "$BeanContext"},
      {"java.beans.EventHandler", "$BeanHandler"},
      {"java.beans.Statement", "$BeanStatement"},
      {"java.beans.Expression", "$BeanStatement"},
      {"java.beans.beancontext.BeanContextChild", "$BeanChild"},
      {"java.beans.beancontext.BeanContextChildSupport", "$BeanChild"},
      {"java.beans.beancontext.BeanContext", "$BeanContext"},
      {"java.beans.beancontext.BeanContextSupport", "$BeanContext"},
      {"java.beans.beancontext.BeanContextServices", "$BeanServices"},
      {"java.beans.beancontext.BeanContextServicesSupport", "$BeanServices"},
      {"java.beans.beancontext.BeanContextEvent", "$ContextEvent"},
      {"java.beans.beancontext.BeanContextMembershipEvent", "$MembershipEvent"},
      {"java.beans.beancontext.BeanContextServiceAvailableEvent", "$ServiceEvent"},
      {"java.beans.beancontext.BeanContextServiceRevokedEvent", "$ServiceEvent"},
  };

  for (size_t i = 0; i < sizeof(types) / sizeof(types[0]); i++) {
    if (!strcmp(owner, types[i].owner)) {
      return types[i].target;
    }
  }
  return NULL;
}

static const char *bean_type(const char *owner) {
  const char *value = bean_values_type(owner);
  if (value) {
    return value;
  }
  if (!strcmp(owner, "java.beans.PropertyEditor") ||
      !strcmp(owner, "java.beans.PropertyEditorSupport")) {
    return "$BeanEditor";
  }
  if (!strcmp(owner, "java.beans.PropertyChangeSupport")) {
    return "$BeanChanges";
  }
  if (!strcmp(owner, "java.beans.PropertyChangeListenerProxy")) {
    return "$BoundListener";
  }
  return NULL;
}

static const JavaFn *function_type(const char *type) {
  if (!type) {
    return NULL;
  }
  static const JavaFn task = {"java.util.concurrent.Callable", "call", "$0", NULL,
                              NULL};
  size_t length = strcspn(type, "<");
  if (length == strlen(task.name) && !strncmp(type, task.name, length)) {
    return &task;
  }
  static const JavaFn listeners[] = {
      {"java.lang.Runnable", "run", "void", NULL, NULL},
      {"javax.management.NotificationListener", "handleNotification", "void", "any",
       "any"},
      {"javax.management.NotificationFilter", "isNotificationEnabled", "boolean", "any",
       NULL},
      {"org.w3c.dom.events.EventListener", "handleEvent", "void", "any", NULL},
      {"org.w3c.dom.traversal.NodeFilter", "acceptNode", "short", "any", NULL},
      {"javax.swing.event.TableModelListener", "tableChanged", "void", "any", NULL},
      {"javax.swing.event.ListSelectionListener", "valueChanged", "void", "any", NULL},
      {"javax.swing.event.CaretListener", "caretUpdate", "void", "any", NULL},
      {"javax.swing.event.TreeSelectionListener", "valueChanged", "void", "any", NULL},
      {"java.util.logging.Filter", "isLoggable", "boolean", "any", NULL},
      {"java.awt.print.Printable", "print", "int", "any", "java.awt.print.PageFormat"},
      {"javax.swing.event.UndoableEditListener", "undoableEditHappened", "void", "any",
       NULL},
      {"java.beans.VetoableChangeListener", "vetoableChange", "void", "any", NULL},
      {"java.beans.ExceptionListener", "exceptionThrown", "void", "any", NULL},
      {"java.beans.beancontext.BeanContextServiceRevokedListener", "serviceRevoked",
       "void", "any", NULL},
      {"java.beans.PropertyChangeListener", "propertyChange", "void", "any", NULL},
      {"java.awt.event.HierarchyListener", "hierarchyChanged", "void", "any", NULL},
      {"java.awt.event.MouseWheelListener", "mouseWheelMoved", "void", "any", NULL},
      {"javax.swing.event.HyperlinkListener", "hyperlinkUpdate", "void", "any", NULL},
      {"java.awt.event.ActionListener", "actionPerformed", "void", "any", NULL},
      {"java.awt.event.ItemListener", "itemStateChanged", "void", "any", NULL},
      {"javax.swing.event.ChangeListener", "stateChanged", "void", "any", NULL},
      {"java.awt.event.AdjustmentListener", "adjustmentValueChanged", "void", "any",
       NULL},
  };
  for (size_t i = 0; i < sizeof listeners / sizeof *listeners; i++) {
    if (!strcmp(type, listeners[i].name)) {
      return &listeners[i];
    }
  }
  if (!strncmp(type, "java.util.function.", 19)) {
    type += 19;
  } else if (!strncmp(type, "java.util.Comparator", 20)) {
    type += 10;
  } else {
    return NULL;
  }
  size_t n = strcspn(type, "<");
  for (size_t i = 0; i < sizeof java_functions / sizeof *java_functions; i++) {
    if (strlen(java_functions[i].name) == n &&
        !strncmp(type, java_functions[i].name, n)) {
      return &java_functions[i];
    }
  }
  return NULL;
}

static const char *fn_arg(Java *j, const char *decl, const char *value) {
  if (value && !strcmp(value, "long")) {
    return "number";
  }
  if (!value || value[0] != '$') {
    return value;
  }
  const char *p = strchr(decl, '<');
  if (!p) {
    return "Object";
  }
  for (int i = 0; i < value[1] - '0'; i++) {
    p = strchr(p + 1, ',');
    if (!p) {
      return "Object";
    }
  }
  p++;
  const char *type = source_text(j->l.source->arena, p, strcspn(p, ",>"));
  return !strcmp(type, "string") ? "String" : type;
}

static Name *fn_descriptor(Java *j, const char *target, const JavaFn *fn) {
  Name *m = source_alloc(j->l.source->arena, sizeof *m);
  *m = (Name){.name = fn->method,
              .type = fn_arg(j, target, fn->result),
              .parameter = fn_arg(j, target, fn->a)};
  if (!strcmp(fn->name, "java.util.concurrent.Callable")) {
    m->thrown = "Exception";
  }
  if (!strcmp(fn->name, "java.beans.VetoableChangeListener")) {
    m->thrown = "java.beans.PropertyVetoException";
  }
  if (!strcmp(fn->name, "java.awt.print.Printable")) {
    declare(j, &m->arguments, "pageIndex", "int", 0);
    m->thrown = "java.awt.print.PrinterException";
  }
  if (fn->b) {
    declare(j, &m->arguments, "y", fn_arg(j, target, fn->b), 0);
  }
  if (fn->a) {
    declare(j, &m->arguments, "x", m->parameter, 0);
  }
  return m;
}

static const char function_support[] =
    "class $JavaFn{ hyperlinkUpdate(e:any){this.call(e);}  "
    "undoableEditHappened(e:any){this.call(e);} "
    "handleEvent(e:any):void{this.call(e);}acceptNode(n:any):number{return "
    "this.call(n);} "
    "vetoableChange(e:any){this.call(e);}exceptionThrown(e:any){this.call(e);}"
    "handleNotification(e:any,h:any):void{this.call(e,h);}"
    "isNotificationEnabled(e:any):boolean{return this.call(e);}"
    "serviceRevoked(e:any){this.call(e);}"
    "propertyChange(e:any){this.call(e);}hierarchyChanged(e:any){this.call(e);}"
    "mouseWheelMoved(e:any){this.call(e);} "
    "tableChanged(e:any):void{this.call(e);} "
    "caretUpdate(e:any):void{this.call(e);} "
    "valueChanged(e:any):void{this.call(e);} "
    "isLoggable(r:any):boolean{return this.call(r);} "
    "print(g:any,p:any,i:number):number{return this.call(g,p,i);} "
    "actionPerformed(event:any):void{this.call(event);} "
    "itemStateChanged(event:any):void{this.call(event);} "
    "stateChanged(event:any):void{this.call(event);} "
    "adjustmentValueChanged(event:any):void{this.call(event);} "

    "equals(v:unknown):boolean{return this===v;} "
    "run():void{this.call();} "
    "call:any;constructor(f:any){this.call=f;} "
    "apply(...a:any[]):any{return a.length===2?this.call(a[0],a[1]):this.call(a[0]);} "
    "applyAsInt(...a:any[]):number{return "
    "this.apply(a[0],a[1])|0;}applyAsLong(...a:any[]):number{return "
    "this.apply(a[0],a[1]);}applyAsDouble(...a:any[]):number{return "
    "this.apply(a[0],a[1]);} "
    "accept(...a:any[]){this.call(a[0],a[1]);}test(...a:any[]):boolean{return "
    "this.call(a[0],a[1]);}compare(a:any,b:any):number{return this.call(a,b);} "
    "get():any{return this.call();}getAsBoolean():boolean{return "
    "this.call();}getAsDouble():number{return this.call();}getAsInt():number{return "
    "this.call();}getAsLong():number{return this.call();} "
    "compose(before:$JavaFn):$JavaFn{if(before===null)throw new "
    "Error('NullPointerException');const fn=this.call;return new "
    "$JavaFn((x:any)=>fn(before.call(x)));} "
    "andThen(after:$JavaFn):$JavaFn{if(after===null)throw new "
    "Error('NullPointerException');const fn=this.call;return new "
    "$JavaFn((x:any,y:any)=>after.call(fn(x,y)));} "
    "chainConsumer(after:$JavaFn):$JavaFn{if(after===null)throw new "
    "Error('NullPointerException');const fn=this.call;return new "
    "$JavaFn((x:any,y:any)=>{fn(x,y);after.call(x,y);});} "
    "negate():$JavaFn{const fn=this.call;return new $JavaFn((x:any,y:any)=>!fn(x,y));} "
    "and(other:$JavaFn):$JavaFn{if(other===null)throw new "
    "Error('NullPointerException');const fn=this.call;return new "
    "$JavaFn((x:any,y:any)=>fn(x,y)&&other.test(x,y));} "
    "or(other:$JavaFn):$JavaFn{if(other===null)throw new "
    "Error('NullPointerException');const fn=this.call;return new "
    "$JavaFn((x:any,y:any)=>fn(x,y)||other.test(x,y));}} "
    "function $makeFn(op:string,a?:any):$JavaFn{if(op==='identity')return new "
    "$JavaFn((x:any)=>x);if(op==='isEqual')return new "
    "$JavaFn((x:any)=>a===null?x===null:typeof a==='object'&&typeof "
    "a.equals==='function'?a.equals(x):a===x);if(a===null)throw new "
    "Error('NullPointerException');if(op==='not')return a.negate();return new "
    "$JavaFn((x:any,y:any)=>(op==='minBy'?a.compare(x,y)<=0:a.compare(x,y)>=0)?x:y);} ";
