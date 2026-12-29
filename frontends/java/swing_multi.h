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

/* The abstract UI contracts and the live vector dispatch must agree on
 * argument order. The same lists describe both sides of each operation. */
#define COMBO_UI(C, Q)                                                                 \
  C(setPopupVisible, "c:any,v:boolean", "c,v")                                         \
  Q(isPopupVisible, "c:any", "c", "boolean")                                           \
  Q(isFocusTraversable, "c:any", "c", "boolean")
#define FILE_UI(C, Q)                                                                  \
  Q(getAcceptAllFileFilter, "c:any", "c", "any")                                       \
  Q(getFileView, "c:any", "c", "any")                                                  \
  Q(getApproveButtonText, "c:any", "c", "any")                                         \
  Q(getDialogTitle, "c:any", "c", "any")                                               \
  C(rescanCurrentDirectory, "c:any", "c")                                              \
  C(ensureFileIsVisible, "c:any,file:any", "c,file")
#define LIST_UI(C, Q)                                                                  \
  Q(locationToIndex, "c:any,p:any", "c,p", "number")                                   \
  Q(indexToLocation, "c:any,n:number", "c,n", "any")                                   \
  Q(getCellBounds, "c:any,a:number,b:number", "c,a,b", "any")
#define OPTION_UI(C, Q)                                                                \
  C(selectInitialValue, "c:any", "c")                                                  \
  Q(containsCustomComponents, "c:any", "c", "boolean")
#define SPLIT_UI(C, Q)                                                                 \
  C(resetToPreferredSizes, "c:any", "c")                                               \
  C(setDividerLocation, "c:any,x:number", "c,x")                                       \
  Q(getDividerLocation, "c:any", "c", "number")                                        \
  Q(getMinimumDividerLocation, "c:any", "c", "number")                                 \
  Q(getMaximumDividerLocation, "c:any", "c", "number")                                 \
  C(finishedPaintingChildren, "c:any,g:any", "c,g")
#define TAB_UI(C, Q)                                                                   \
  Q(tabForCoordinate, "c:any,x:number,y:number", "c,x,y", "number")                    \
  Q(getTabBounds, "c:any,n:number", "c,n", "any")                                      \
  Q(getTabRunCount, "c:any", "c", "number")
#define TREE_UI(C, Q)                                                                  \
  Q(getPathBounds, "c:any,p:any", "c,p", "any")                                        \
  Q(getPathForRow, "c:any,n:number", "c,n", "any")                                     \
  Q(getRowForPath, "c:any,p:any", "c,p", "number")                                     \
  Q(getRowCount, "c:any", "c", "number")                                               \
  Q(getClosestPathForLocation, "c:any,x:number,y:number", "c,x,y", "any")              \
  Q(isEditing, "c:any", "c", "boolean")                                                \
  Q(stopEditing, "c:any", "c", "boolean")                                              \
  C(cancelEditing, "c:any", "c")                                                       \
  C(startEditingAtPath, "c:any,p:any", "c,p")                                          \
  Q(getEditingPath, "c:any", "c", "any")

#define UI_COMMAND(name, params, args) "abstract " #name "(" params "):void;"
#define UI_QUERY(name, params, args, result)                                           \
  "abstract " #name "(" params "):" result ";"
#define UI_CONTRACT(role, methods)                                                     \
  "abstract class $" #role                                                             \
  "UI extends $UIDelegate { " methods(UI_COMMAND, UI_QUERY) "} "
#define UI_CONTRACTS                                                                   \
  UI_CONTRACT(ComboBox, COMBO_UI)                                                      \
  UI_CONTRACT(List, LIST_UI)                                                           \
  UI_CONTRACT(OptionPane, OPTION_UI)                                                   \
  UI_CONTRACT(SplitPane, SPLIT_UI)                                                     \
  UI_CONTRACT(TabbedPane, TAB_UI)                                                      \
  UI_CONTRACT(Tree, TREE_UI)
#define UI_DISPATCH                                                                    \
  COMBO_UI(MULTI_COMMAND, MULTI_QUERY)                                                 \
  FILE_UI(MULTI_COMMAND, MULTI_QUERY)                                                  \
  LIST_UI(MULTI_COMMAND, MULTI_QUERY)                                                  \
  OPTION_UI(MULTI_COMMAND, MULTI_QUERY)                                                \
  SPLIT_UI(MULTI_COMMAND, MULTI_QUERY)                                                 \
  TAB_UI(MULTI_COMMAND, MULTI_QUERY)                                                   \
  TREE_UI(MULTI_COMMAND, MULTI_QUERY)                                                  \
  MULTI_QUERY(isPopupTrigger, "e:any", "e", "boolean")

static const char *specialized_ui(const char *name) {
  static const char *roles[] = {"ComboBoxUI",   "FileChooserUI", "ListUI",
                                "OptionPaneUI", "PopupMenuUI",   "SplitPaneUI",
                                "TabbedPaneUI", "TreeUI",        NULL};
  if (!strncmp(name, "javax.swing.plaf.", 17)) {
    for (int i = 0; roles[i]; i++) {
      if (!strcmp(name + 17, roles[i])) {
        return roles[i];
      }
    }
  }
  return NULL;
}

static const char swing_multi_support[] =
    UI_CONTRACTS "abstract class $FileChooserUI extends $UIDelegate { " FILE_UI(
        UI_COMMAND,
        UI_QUERY) "getDefaultButton(c:any):any{return null;}} "
                  "class $PopupMenuUI extends $UIDelegate "
                  "{isPopupTrigger(e:any):boolean{return e.isPopupTrigger();}} "
                  "class $MultiUIDelegate extends $UIDelegate { "
                  "uis=new $Sequence('Vector');constructor(cls:any=null){super(cls);} "
                  "getUIs():any{return "
                  "this.uis.size()?this.uis.toArray():null;} " MULTI_METHODS UI_DISPATCH
                  "getDefaultButton(c:any):any{return null;} } ";
#undef UI_CONTRACTS
#undef UI_CONTRACT
#undef UI_COMMAND
#undef UI_QUERY
#undef UI_DISPATCH
#undef COMBO_UI
#undef FILE_UI
#undef LIST_UI
#undef OPTION_UI
#undef SPLIT_UI
#undef TAB_UI
#undef TREE_UI
#undef MULTI_METHODS
#undef MULTI_COMMAND
#undef MULTI_QUERY
