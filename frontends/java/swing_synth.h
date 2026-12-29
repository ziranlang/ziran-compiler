#define SYNTH_OVERLOADS(X)                                                             \
  X(paintProgressBarBackground, 6, 7)                                                  \
  X(paintProgressBarBorder, 6, 7)                                                      \
  X(paintScrollBarBackground, 6, 7)                                                    \
  X(paintScrollBarBorder, 6, 7)                                                        \
  X(paintScrollBarTrackBackground, 6, 7)                                               \
  X(paintScrollBarTrackBorder, 6, 7)                                                   \
  X(paintSeparatorBackground, 6, 7)                                                    \
  X(paintSeparatorBorder, 6, 7)                                                        \
  X(paintSliderBackground, 6, 7)                                                       \
  X(paintSliderBorder, 6, 7)                                                           \
  X(paintSliderTrackBackground, 6, 7)                                                  \
  X(paintSliderTrackBorder, 6, 7)                                                      \
  X(paintSplitPaneDividerBackground, 6, 7)                                             \
  X(paintTabbedPaneTabAreaBackground, 6, 7)                                            \
  X(paintTabbedPaneTabAreaBorder, 6, 7)                                                \
  X(paintTabbedPaneTabBackground, 7, 8)                                                \
  X(paintTabbedPaneTabBorder, 7, 8)                                                    \
  X(paintToolBarBackground, 6, 7)                                                      \
  X(paintToolBarBorder, 6, 7)                                                          \
  X(paintToolBarContentBackground, 6, 7)                                               \
  X(paintToolBarContentBorder, 6, 7)                                                   \
  X(paintToolBarDragWindowBackground, 6, 7)                                            \
  X(paintToolBarDragWindowBorder, 6, 7)

/* The orientation-aware overload invokes the shorter virtual method, including
 * a subclass override. Tab painters also pass the tab index through. */
#define PAINT_ARGS "c:any,g:any,x:number,y:number,w:number,h:number"
#define PAINT6(name) #name "(" PAINT_ARGS "):void{} "
#define PAINT7(name) #name "(" PAINT_ARGS ",dir:number):void{} "
#define PAINT_PAIR(name) PAINT6(paint##name##Background) PAINT6(paint##name##Border)
#define PAINT_FORWARD6(name)                                                           \
  #name "$$arity6(" PAINT_ARGS "):void{} " #name "$$arity7(" PAINT_ARGS                \
        ",dir:number):void{this." #name "$$arity6(c,g,x,y,w,h);} "
#define PAINT_FORWARD7(name)                                                           \
  #name "$$arity7(" PAINT_ARGS ",tab:number):void{} " #name "$$arity8(" PAINT_ARGS     \
        ",tab:number,dir:number):void{this." #name "$$arity7(c,g,x,y,w,h,tab);} "
#define PAINT_FORWARD(name, shorter, longer) PAINT_FORWARD##shorter(name)
/* The other hooks leave the Graphics untouched until a subclass paints. */
#define SYNTH_HOOKS                                                                    \
  PAINT_PAIR(ArrowButton)                                                              \
  PAINT7(paintArrowButtonForeground)                                                   \
  PAINT_PAIR(Button)                                                                   \
  PAINT_PAIR(CheckBox)                                                                 \
  PAINT_PAIR(CheckBoxMenuItem)                                                         \
  PAINT_PAIR(ColorChooser)                                                             \
  PAINT_PAIR(ComboBox)                                                                 \
  PAINT_PAIR(DesktopIcon)                                                              \
  PAINT_PAIR(DesktopPane)                                                              \
  PAINT_PAIR(EditorPane)                                                               \
  PAINT_PAIR(FileChooser)                                                              \
  PAINT_PAIR(FormattedTextField)                                                       \
  PAINT_PAIR(InternalFrame)                                                            \
  PAINT_PAIR(InternalFrameTitlePane)                                                   \
  PAINT_PAIR(Label)                                                                    \
  PAINT_PAIR(List)                                                                     \
  PAINT_PAIR(Menu)                                                                     \
  PAINT_PAIR(MenuBar)                                                                  \
  PAINT_PAIR(MenuItem)                                                                 \
  PAINT_PAIR(OptionPane)                                                               \
  PAINT_PAIR(Panel)                                                                    \
  PAINT_PAIR(PasswordField)                                                            \
  PAINT_PAIR(PopupMenu)                                                                \
  PAINT7(paintProgressBarForeground)                                                   \
  PAINT_PAIR(RadioButton)                                                              \
  PAINT_PAIR(RadioButtonMenuItem)                                                      \
  PAINT_PAIR(RootPane)                                                                 \
  PAINT7(paintScrollBarThumbBackground)                                                \
  PAINT7(paintScrollBarThumbBorder)                                                    \
  PAINT_PAIR(ScrollPane)                                                               \
  PAINT7(paintSeparatorForeground)                                                     \
  PAINT7(paintSliderThumbBackground)                                                   \
  PAINT7(paintSliderThumbBorder)                                                       \
  PAINT_PAIR(Spinner)                                                                  \
  PAINT_PAIR(SplitPane)                                                                \
  PAINT7(paintSplitPaneDividerForeground)                                              \
  PAINT7(paintSplitPaneDragDivider)                                                    \
  PAINT_PAIR(TabbedPane)                                                               \
  PAINT_PAIR(TabbedPaneContent)                                                        \
  PAINT_PAIR(Table)                                                                    \
  PAINT_PAIR(TableHeader)                                                              \
  PAINT_PAIR(TextArea)                                                                 \
  PAINT_PAIR(TextField)                                                                \
  PAINT_PAIR(TextPane)                                                                 \
  PAINT_PAIR(ToggleButton)                                                             \
  PAINT_PAIR(ToolTip)                                                                  \
  PAINT_PAIR(Tree)                                                                     \
  PAINT_PAIR(TreeCell)                                                                 \
  PAINT6(paintTreeCellFocus)                                                           \
  PAINT_PAIR(Viewport)
static const char synth_painter_support[] =
    "abstract class $SynthPainter { " SYNTH_HOOKS SYNTH_OVERLOADS(PAINT_FORWARD) "} ";
#undef SYNTH_HOOKS
#undef PAINT_FORWARD
#undef PAINT_FORWARD7
#undef PAINT_FORWARD6
#undef PAINT_PAIR
#undef PAINT7
#undef PAINT6
#undef PAINT_ARGS

/* Bind inherited overloads even when a painter overrides just one arity. */
static void synth_painter_slots(Java *j, Name **members) {
  static const struct {
    const char *name;
    int first, last;
  } slots[] = {

#define PAINT_SLOT(name, first, last) {#name, first, last},
      SYNTH_OVERLOADS(PAINT_SLOT)
#undef PAINT_SLOT
  };
  for (size_t i = 0; i < sizeof slots / sizeof *slots; i++) {
    const char *name = slots[i].name;
    for (int arity = slots[i].first; arity <= slots[i].last; arity++) {
      Name *m = lookup(*members, name);
      while (m && m->arity != arity) {
        m = lookup(m->next, name);
      }
      if (!m) {
        declare(j, members, name, "void", 0);
        m = *members;
        m->arity = arity;
        m->is_method = 1;
      }
      if (!m->overload) {
        m->by_arity = 1;
        m->overload = format(j, "%s$$arity%d", name, arity);
      }
    }
  }
}

#undef SYNTH_OVERLOADS

static const char *synth_type(const char *owner) {
  if (!owner || strncmp(owner, "javax.swing.plaf.synth.", 23)) {
    return NULL;
  }
  const char *name = owner + 23;
  if (!strcmp(name, "SynthPainter")) {
    return "$SynthPainter";
  }
  if (!strcmp(name, "SynthContext")) {
    return "$SynthContext";
  }
  if (!strcmp(name, "SynthStyle")) {
    return "$SynthStyle";
  }
  if (!strcmp(name, "SynthStyleFactory")) {
    return "$SynthStyleFactory";
  }
  if (!strcmp(name, "ColorType")) {
    return "$SynthColorType";
  }
  return NULL;
}

static const char synth_support[] =
    "class $SynthContext {component:any;region:any;style:any;state:number;"
    "constructor(c:any,r:any,s:any,t:number){if(c===null||r===null||s===null)throw new "
    "Error('NullPointerException');"
    "this.component=c;this.region=r;this.style=s;this.state=t;}"
    "getComponent():any{return this.component;}getRegion():any{return this.region;}"
    "getStyle():any{return this.style;}getComponentState():number{return this.state;}} "
    "let $nextColorType=0;class $SynthColorType {description:string;index:number;"
    "constructor(s:string){if(s===null)throw new "
    "Error('NullPointerException');this.description=s;this.index=$nextColorType++;}"
    "getID():number{return this.index;}toString():string{return this.description;}"
    "static FOREGROUND=new $SynthColorType('Foreground');static BACKGROUND=new "
    "$SynthColorType('Background');"
    "static TEXT_FOREGROUND=new $SynthColorType('TextForeground');static "
    "TEXT_BACKGROUND=new $SynthColorType('TextBackground');"
    "static FOCUS=new $SynthColorType('Focus');static MAX_COUNT=$nextColorType;} "
    "abstract class $SynthStyleFactory {abstract getStyle(c:any,r:any):any;} "
    "abstract class $SynthStyle {abstract getColorForState(c:any,t:any):any;abstract "
    "getFontForState(c:any):any;"
    "getPainter(c:any):any{return null;}isOpaque(c:any):boolean{return true;}"
    "getInsets(c:any,i:any):any{if(i===null)return new "
    "$Insets(0,0,0,0);i.top=0;i.left=0;i.bottom=0;i.right=0;return i;} } ";
