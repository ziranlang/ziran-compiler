/* The overloads have identical tree semantics. Keep the interface methods and
 * the actual forwarding calls together so each callback retains its name. */
#define AWT_Component(M)                                                               \
  M(componentHidden) M(componentMoved) M(componentResized) M(componentShown)
#define AWT_Container(M) M(componentAdded) M(componentRemoved)
#define AWT_Focus(M) M(focusGained) M(focusLost)
#define AWT_HierarchyBounds(M) M(ancestorMoved) M(ancestorResized)
#define AWT_Key(M) M(keyPressed) M(keyReleased) M(keyTyped)
#define AWT_Mouse(M)                                                                   \
  M(mouseClicked) M(mouseEntered) M(mouseExited) M(mousePressed) M(mouseReleased)
#define AWT_MouseMotion(M) M(mouseDragged) M(mouseMoved)
#define AWT_MouseWheel(M) M(mouseWheelMoved)
#define AWT_WindowFocus(M) M(windowGainedFocus) M(windowLostFocus)
#define AWT_Window(M)                                                                  \
  M(windowActivated)                                                                   \
  M(windowClosed)                                                                      \
  M(windowClosing)                                                                     \
  M(windowDeactivated)                                                                 \
  M(windowDeiconified)                                                                 \
  M(windowIconified)                                                                   \
  M(windowOpened)
#define AWT_WindowState(M) M(windowStateChanged)
#define AWT_LISTENERS(X, M)                                                            \
  X(Action, Action, M(actionPerformed))                                                \
  X(Adjustment, Adjustment, M(adjustmentValueChanged))                                 \
  X(Component, Component, AWT_Component(M))                                            \
  X(Container, Container, AWT_Container(M))                                            \
  X(Focus, Focus, AWT_Focus(M))                                                        \
  X(HierarchyBounds, Hierarchy, AWT_HierarchyBounds(M))                                \
  X(Hierarchy, Hierarchy, M(hierarchyChanged))                                         \
  X(InputMethod, InputMethod, M(caretPositionChanged) M(inputMethodTextChanged))       \
  X(Item, Item, M(itemStateChanged))                                                   \
  X(Key, Key, AWT_Key(M))                                                              \
  X(Mouse, Mouse, AWT_Mouse(M))                                                        \
  X(MouseMotion, Mouse, AWT_MouseMotion(M))                                            \
  X(MouseWheel, MouseWheel, AWT_MouseWheel(M))                                         \
  X(Text, Text, M(textValueChanged))                                                   \
  X(WindowFocus, Window, AWT_WindowFocus(M))                                           \
  X(Window, Window, AWT_Window(M))                                                     \
  X(WindowState, Window, AWT_WindowState(M))

#define AWT_ENTRY(kind, event, methods)                                                \
  {#kind "Listener", #event "Event", "$Awt" #kind "Listener"},

static const char *awt_callback_type(const char *name) {
  static const struct {
    const char *listener, *event, *target;
  } types[] = {AWT_LISTENERS(AWT_ENTRY, AWT_METHOD)};

  if (!name || strncmp(name, "java.awt.event.", 15)) {
    return NULL;
  }
  if (!strcmp(name + 15, "TextEvent")) {
    return "($TextEvent|null)";
  }
  if (!strcmp(name + 15, "InputMethodEvent")) {
    return "($InputMethodEvent|null)";
  }
  for (size_t i = 0; i < sizeof types / sizeof *types; i++) {
    if (!strcmp(name + 15, types[i].listener)) {
      return types[i].target;
    }
    if (!strcmp(name + 15, types[i].event)) {
      return "($JavaEvent|null)";
    }
  }
  return NULL;
}

#undef AWT_ENTRY

#define AWT_ADAPTER_TYPES(X)                                                           \
  X(Component)                                                                         \
  X(Container) X(Focus) X(HierarchyBounds) X(Key) X(Mouse) X(MouseMotion) X(Window)
#define AWT_TYPE(kind)                                                                 \
  if (!strcmp(name, "java.awt.event." #kind "Adapter"))                                \
    return "$Awt" #kind "Adapter";

static const char *awt_adapter_type(const char *name) {
  if (name && !strncmp(name, "java.awt.event.", 15)) {
    AWT_ADAPTER_TYPES(AWT_TYPE)
  }
  return NULL;
}

#undef AWT_TYPE
#undef AWT_ADAPTER_TYPES

/* Adapter methods intentionally leave their events untouched. Mouse and
 * Window adapters implement additional listener interfaces in the JDK. */
#define AWT_EMPTY(name) #name "(e:any):void{} "
#define AWT_DEFAULTS(kind)                                                             \
  "'[[java:java.awt.event." #kind "Listener]]'=true;" AWT_##kind(AWT_EMPTY)
#define AWT_ADAPTER(kind, extra)                                                       \
  "class $Awt" #kind "Adapter {" AWT_DEFAULTS(kind) extra "} "
static const char awt_adapter_support[] =
    AWT_ADAPTER(Component, "") AWT_ADAPTER(Container, "") AWT_ADAPTER(Focus, "")
        AWT_ADAPTER(HierarchyBounds, "") AWT_ADAPTER(Key, "")
            AWT_ADAPTER(Mouse, AWT_DEFAULTS(MouseMotion) AWT_DEFAULTS(MouseWheel))
                AWT_ADAPTER(MouseMotion, "") AWT_ADAPTER(
                    Window, AWT_DEFAULTS(WindowFocus) AWT_DEFAULTS(WindowState));
#undef AWT_ADAPTER
#undef AWT_EMPTY
#undef AWT_DEFAULTS

#define AWT_CONTRACT(kind, event, methods)                                             \
  "interface $Awt" #kind "Listener {'[[java:java.awt.event." #kind                     \
  "Listener]]'?:boolean;" methods "} "
#define AWT_SIGNATURE(name) #name "(e:any):void;"
#define AWT_BODY(kind, event, methods) methods
#define AWT_FORWARD(name)                                                              \
  #name "(e:any):void{this.a." #name "(e);this.b." #name "(e);} "
#define AWT_INTERFACES AWT_LISTENERS(AWT_CONTRACT, AWT_SIGNATURE)
#define AWT_METHODS AWT_LISTENERS(AWT_BODY, AWT_FORWARD)
static const char awt_multicast_support[] = AWT_INTERFACES
    "class $AwtMulticaster {a:any;b:any;constructor(a:any,b:any){this.a=a;this.b=b;}"
    "remove(old:any):any{if(old===this.a)return this.b;if(old===this.b)return this.a;"
    " const a=$awtRemove(this.a,old);const b=$awtRemove(this.b,old);"
    " return a===this.a&&b===this.b?this:$awtAdd(a,b);}" AWT_METHODS "} "
    "function $awtAdd(a:any,b:any):any{return a===null?b:b===null?a:new "
    "$AwtMulticaster(a,b);} "
    "function $awtRemove(tree:any,old:any):any{if(tree===old||tree===null)return null;"
    " return tree instanceof $AwtMulticaster?tree.remove(old):tree;} "
    "function $awtListeners(tree:any,type:any):any[]{if(type===null)throw new "
    "Error('NullPointerException');"
    " const found:any[]=[];const pending:any[]=[tree];while(pending.length){const "
    "node=pending.pop();"
    " if(node instanceof $AwtMulticaster){pending.push(node.b);pending.push(node.a);}"
    " else "
    "if(node!==null&&(type.getName()==='java.util.EventListener'||type.isInstance(node)"
    "))found.push(node);}return found;} ";
#undef AWT_INTERFACES
#undef AWT_METHODS
#undef AWT_FORWARD
#undef AWT_BODY
#undef AWT_SIGNATURE
#undef AWT_CONTRACT
#undef AWT_LISTENERS
#undef AWT_Component
#undef AWT_Container
#undef AWT_Focus
#undef AWT_HierarchyBounds
#undef AWT_Key
#undef AWT_Mouse
#undef AWT_MouseMotion
#undef AWT_Window
#undef AWT_MouseWheel
#undef AWT_WindowFocus
#undef AWT_WindowState
