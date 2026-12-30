/* Headless Swing state. Component properties use ordinary JavaBean accessors.
 * Shared models keep a separate identity and enforce range invariants. */
static int border_type(const char *owner) {
  if (strncmp(owner, "javax.swing.border.", 19)) {
    return 0;
  }
  const char *k = owner + 19;
  if (!strcmp(k, "Border") || !strcmp(k, "AbstractBorder")) {
    return 1;
  }
  static const char *names[] = {
      "LineBorder",      "EmptyBorder", "CompoundBorder", "EtchedBorder", "BevelBorder",
      "SoftBevelBorder", "MatteBorder", "StrokeBorder",   "TitledBorder", NULL};
  for (int i = 0; names[i]; i++) {
    if (!strcmp(k, names[i])) {
      return 2;
    }
  }
  return 0;
}

static const char *sdk_call(Java *j, const char *owner, Lexer *look);

#include "swing_plaf_types.h"

#include "swing_layout_calls.h"

static const char *border_factory(Java *j) {
  const char *cast = swing_style_cast(j);
  if (cast) {
    return cast;
  }
  const char *layout = swing_layout_call(j);
  if (layout) {
    return layout;
  }
  Lexer map_look;
  const char *method_map = sdk_call(j, "javax.swing.text.JTextComponent", &map_look);
  if (method_map &&
      (!strcmp(method_map, "addKeymap") || !strcmp(method_map, "removeKeymap") ||
       !strcmp(method_map, "getKeymap"))) {
    while (j->l.token.start < map_look.token.start) {
      next(j);
    }
    j->swing = 1;
    write_word(j, "$keymap");
    argument_list(j, format(j, "'%s'", method_map));
    return "javax.swing.text.Keymap";
  }
  const char *plaf = plaf_call(j);
  if (plaf) {
    return plaf;
  }
  Lexer look;
  const char *owner_key[] = {"java.awt.Cursor", "javax.swing.KeyStroke",
                             "java.awt.AWTKeyStroke"};
  for (int i = 0; i < 3; i++) {
    const char *key_method = sdk_call(j, owner_key[i], &look);
    if (!key_method) {
      continue;
    }
    if (i == 0 ? strcmp(key_method, "getDefaultCursor") &&
                     strcmp(key_method, "getPredefinedCursor")
               : strcmp(key_method, i == 1 ? "getKeyStroke" : "getAWTKeyStroke") &&
                     strcmp(key_method, i == 1 ? "getKeyStrokeForEvent"
                                               : "getAWTKeyStrokeForEvent")) {
      continue;
    }
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    j->swing = 1;
    write_word(j, i == 0 ? "$cursor" : "$stroke");
    argument_list(j, i == 0 ? NULL : i == 1 ? "false" : "true");
    return owner_key[i];
  }
  const char *method = sdk_call(j, "javax.swing.BorderFactory", &look);
  if (!method || strncmp(method, "create", 6)) {
    return NULL;
  }
  const char *kind = method + 6, *extra = "";
  if (!strncmp(kind, "Raised", 6)) {
    kind += 6;
    extra = ",0";
  } else if (!strncmp(kind, "Lowered", 7)) {
    kind += 7;
    extra = ",1";
  }
  const char *owner = format(j, "javax.swing.border.%s", kind);
  if (border_type(owner) != 2) {
    return NULL;
  }
  while (j->l.token.start < look.token.start) {
    next(j);
  }
  j->swing = 1;
  write_word(j, "new $Border");
  argument_list(j, format(j, "'%s'%s", kind, extra));
  return owner;
}

static const char *edit_type(const char *owner) {
  if (!strcmp(owner, "javax.swing.event.UndoableEditEvent")) {
    return "$EditEvent";
  }
  if (!strcmp(owner, "javax.swing.undo.UndoableEditSupport")) {
    return "$EditSupport";
  }
  if (!strcmp(owner, "javax.swing.undo.AbstractUndoableEdit") ||
      !strcmp(owner, "javax.swing.undo.CompoundEdit") ||
      !strcmp(owner, "javax.swing.undo.UndoManager") ||
      !strcmp(owner, "javax.swing.undo.UndoableEdit")) {
    return "$Edit";
  }
  return NULL;
}

static const char *swing_value_type(Java *j, const char *owner) {
  if (!strcmp(owner, "javax.swing.plaf.synth.SynthContext")) {
    return "$SynthContext";
  }
  if (!strcmp(owner, "javax.swing.BoxLayout") ||
      !strcmp(owner, "javax.swing.OverlayLayout")) {
    return "$BoxLayout";
  }
  if (!strcmp(owner, "javax.swing.Spring")) {
    return "$SpringValue";
  }
  if (!strcmp(owner, "javax.swing.SizeRequirements")) {
    return "$SizeReq";
  }
  if (!strcmp(owner, "javax.swing.Action") ||
      !strcmp(owner, "javax.swing.AbstractAction") ||
      !strcmp(owner, "javax.swing.text.TextAction") ||
      !strcmp(owner, "javax.swing.text.DefaultEditorKit.InsertBreakAction") ||
      !strcmp(owner, "javax.swing.text.DefaultEditorKit.InsertContentAction") ||
      !strcmp(owner, "javax.swing.text.DefaultEditorKit.InsertTabAction") ||
      !strcmp(owner, "javax.swing.text.DefaultEditorKit.DefaultKeyTypedAction")) {
    return "$TextAction";
  }
  if (!strcmp(owner, "javax.swing.text.Keymap")) {
    return "$TextKeymap";
  }
  if (!strcmp(owner, "javax.swing.text.Highlighter") ||
      !strcmp(owner, "javax.swing.text.DefaultHighlighter") ||
      !strcmp(owner, "javax.swing.plaf.basic.BasicTextUI.BasicHighlighter")) {
    return "$Highlighter";
  }
  if (!strcmp(owner, "javax.swing.text.Highlighter.HighlightPainter") ||
      !strcmp(owner, "javax.swing.text.DefaultHighlighter.DefaultHighlightPainter")) {
    return "$HighlightPaint";
  }
  if (!strcmp(owner, "javax.swing.text.Highlighter.Highlight")) {
    return "$HighlightRange";
  }
  if (!strcmp(owner, "javax.swing.text.NavigationFilter")) {
    return "$NavigationFilter";
  }
  if (!strcmp(owner, "javax.swing.text.DefaultFormatterFactory") ||
      !strcmp(owner, "javax.swing.JFormattedTextField.AbstractFormatterFactory")) {
    return "$FormatterFactory";
  }
  if (!strcmp(owner, "javax.swing.text.DefaultFormatter") ||
      !strcmp(owner, "javax.swing.text.InternationalFormatter") ||
      !strcmp(owner, "javax.swing.text.MaskFormatter") ||
      !strcmp(owner, "javax.swing.JFormattedTextField.AbstractFormatter")) {
    return "$FieldFormatter";
  }

  if (!strcmp(owner, "javax.swing.colorchooser.DefaultColorSelectionModel") ||
      !strcmp(owner, "javax.swing.colorchooser.ColorSelectionModel")) {
    return "$ColorModel";
  }
  if (!strcmp(owner, "javax.swing.filechooser.FileView")) {
    return "$FileView";
  }
  if (!strcmp(owner, "javax.swing.filechooser.FileNameExtensionFilter") ||
      !strcmp(owner, "javax.swing.filechooser.FileFilter")) {
    return "$FileFilter";
  }
  if (!strcmp(owner, "javax.swing.ProgressMonitor")) {
    return "$ProgressState";
  }
  if (!strcmp(owner, "javax.swing.Timer")) {
    return "$TimerState";
  }
  const char *plaf = plaf_storage(j, owner);
  if (plaf) {
    return plaf;
  }
  if (!strcmp(owner, "javax.swing.SpinnerNumberModel") ||
      !strcmp(owner, "javax.swing.SpinnerListModel") ||
      !strcmp(owner, "javax.swing.SpinnerModel") ||
      !strcmp(owner, "javax.swing.AbstractSpinnerModel")) {
    return "$SpinnerModel";
  }
  if (!strcmp(owner, "javax.swing.text.DefaultCaret") ||
      !strcmp(owner, "javax.swing.text.Caret")) {
    return "$CaretState";
  }
  if (!strcmp(owner, "javax.swing.event.InternalFrameEvent")) {
    return "$FrameEvent";
  }
  if (!strcmp(owner, "java.awt.Cursor")) {
    return "$Cursor";
  }
  if (!strcmp(owner, "javax.swing.KeyStroke") ||
      !strcmp(owner, "java.awt.AWTKeyStroke")) {
    return "$Stroke";
  }
  if (!strcmp(owner, "javax.swing.InputMap") ||
      !strcmp(owner, "javax.swing.ComponentInputMap") ||
      !strcmp(owner, "javax.swing.ActionMap")) {
    return "$KeyMap";
  }
  if (!strcmp(owner, "javax.swing.event.TableModelEvent") ||
      !strcmp(owner, "javax.swing.event.TableColumnModelEvent")) {
    return "$TableChange";
  }
  if (!strcmp(owner, "javax.swing.table.JTableHeader")) {
    return "$TableHeader";
  }
  return NULL;
}

static int swing_type(Java *j, const char *owner) {
  if (swing_value_type(j, owner)) {
    return 2;
  }
  if (edit_type(owner)) {
    return !strcmp(owner, "javax.swing.undo.UndoableEdit") ? 1 : 2;
  }
  if (border_type(owner)) {
    return border_type(owner);
  }
  if (!strcmp(owner, "javax.swing.ButtonGroup")) {
    return 2;
  }
  if (!strncmp(owner, "javax.swing.table.", 18)) {
    const char *name = owner + 18;
    if (!strcmp(name, "TableColumn") || !strcmp(name, "DefaultTableColumnModel") ||
        !strcmp(name, "DefaultTableModel")) {
      return 2;
    }
    if (!strcmp(name, "TableModel") || !strcmp(name, "AbstractTableModel") ||
        !strcmp(name, "TableColumnModel")) {
      return 1;
    }
  }
  if (!strcmp(owner, "javax.swing.ListModel") ||
      !strcmp(owner, "javax.swing.ComboBoxModel") ||
      !strcmp(owner, "javax.swing.MutableComboBoxModel") ||
      !strcmp(owner, "javax.swing.ListSelectionModel")) {
    return 1;
  }
  static const char *interfaces[] = {"java.awt.Component",
                                     "java.awt.Container",
                                     "java.awt.Adjustable",
                                     "javax.swing.JComponent",
                                     "javax.swing.AbstractButton",
                                     "javax.swing.text.JTextComponent",
                                     "javax.swing.ButtonModel",
                                     "javax.swing.SingleSelectionModel",
                                     "javax.swing.BoundedRangeModel",
                                     NULL};
  static const char *classes[] = {"Box",
                                  "Box.Filler",
                                  "JEditorPane",
                                  "JTextPane",
                                  "JFormattedTextField",
                                  "JColorChooser",
                                  "JFileChooser",
                                  "JSpinner",
                                  "JInternalFrame",
                                  "JInternalFrame.JDesktopIcon",
                                  "JRootPane",
                                  "JDesktopPane",
                                  "JLayeredPane",
                                  "JScrollPane",
                                  "JOptionPane",
                                  "JButton",
                                  "JToggleButton",
                                  "JCheckBox",
                                  "JRadioButton",
                                  "JMenu",
                                  "JMenuItem",
                                  "JCheckBoxMenuItem",
                                  "JRadioButtonMenuItem",
                                  "JSlider",
                                  "JProgressBar",
                                  "JScrollBar",
                                  "JLabel",
                                  "JSeparator",
                                  "JPopupMenu.Separator",
                                  "JToolBar.Separator",
                                  "JTabbedPane",
                                  "JToolBar",
                                  "JToolTip",
                                  "JTextField",
                                  "JTextArea",
                                  "JPasswordField",
                                  "JTable",
                                  "JList",
                                  "JTree",
                                  "JSplitPane",
                                  "JViewport",
                                  "JPopupMenu",
                                  "JPanel",
                                  "JMenuBar",
                                  "DefaultListModel",
                                  "DefaultComboBoxModel",
                                  "DefaultListSelectionModel",
                                  "JComboBox",
                                  "DefaultSingleSelectionModel",
                                  "DefaultButtonModel",
                                  "DefaultBoundedRangeModel",
                                  NULL};
  for (int i = 0; interfaces[i]; i++) {
    if (!strcmp(owner, interfaces[i])) {
      return 1;
    }
  }
  if (!strncmp(owner, "javax.swing.", 12)) {
    for (int i = 0; classes[i]; i++) {
      if (!strcmp(owner + 12, classes[i])) {
        return 2;
      }
    }
  }
  return 0;
}

static const char *swing_storage(Java *j, const char *owner) {
  if (swing_value_type(j, owner)) {
    return swing_value_type(j, owner);
  }
  if (edit_type(owner)) {
    return edit_type(owner);
  }
  if (border_type(owner)) {
    return "$Border";
  }
  if (!strcmp(owner, "javax.swing.ButtonGroup")) {
    return "$ButtonGroup";
  }
  if (!strncmp(owner, "javax.swing.table.", 18)) {
    if (!strcmp(owner + 18, "TableColumn")) {
      return "$TableColumn";
    }
    if (!strcmp(owner + 18, "TableColumnModel") ||
        !strcmp(owner + 18, "DefaultTableColumnModel")) {
      return "$TableColumns";
    }
    return "$TableData";
  }
  if (!strcmp(owner, "javax.swing.ListModel") ||
      !strcmp(owner, "javax.swing.DefaultListModel") ||
      !strcmp(owner, "javax.swing.DefaultComboBoxModel") ||
      !strcmp(owner, "javax.swing.ComboBoxModel") ||
      !strcmp(owner, "javax.swing.MutableComboBoxModel")) {
    return "$ListData";
  }
  if (!strcmp(owner, "javax.swing.ListSelectionModel") ||
      !strcmp(owner, "javax.swing.DefaultListSelectionModel")) {
    return "$ListSelection";
  }
  return "$Swing";
}

/* Use the canonical descriptor so role identity survives comparisons with JDK fields.
 */
static const char *swing_role(Java *j, const char *kind) {
  static const struct {
    const char *kind, *key;
  } roles[] = {
      {"JFileChooser", "javax.accessibility.AccessibleRole.FILE_CHOOSER"},
      {"JColorChooser", "javax.accessibility.AccessibleRole.COLOR_CHOOSER"},
      {"JButton", "javax.accessibility.AccessibleRole.PUSH_BUTTON"},
      {"JToggleButton", "javax.accessibility.AccessibleRole.TOGGLE_BUTTON"},
      {"JCheckBox", "javax.accessibility.AccessibleRole.CHECK_BOX"},
      {"JRadioButton", "javax.accessibility.AccessibleRole.RADIO_BUTTON"},
      {"JMenu", "javax.accessibility.AccessibleRole.MENU"},
      {"JMenuItem", "javax.accessibility.AccessibleRole.MENU_ITEM"},
      {"JCheckBoxMenuItem", "javax.accessibility.AccessibleRole.CHECK_BOX"},
      {"JRadioButtonMenuItem", "javax.accessibility.AccessibleRole.RADIO_BUTTON"},
      {"JSlider", "javax.accessibility.AccessibleRole.SLIDER"},
      {"JProgressBar", "javax.accessibility.AccessibleRole.PROGRESS_BAR"},
      {"JScrollBar", "javax.accessibility.AccessibleRole.SCROLL_BAR"},
      {"JLabel", "javax.accessibility.AccessibleRole.LABEL"},
      {"JSeparator", "javax.accessibility.AccessibleRole.SEPARATOR"},
      {"JTabbedPane", "javax.accessibility.AccessibleRole.PAGE_TAB_LIST"},
      {"JToolBar", "javax.accessibility.AccessibleRole.TOOL_BAR"},
      {"JToolTip", "javax.accessibility.AccessibleRole.TOOL_TIP"},
      {"JTextField", "javax.accessibility.AccessibleRole.TEXT"},
      {"JTextArea", "javax.accessibility.AccessibleRole.TEXT"},
      {"JPasswordField", "javax.accessibility.AccessibleRole.PASSWORD_TEXT"},
      {"JTable", "javax.accessibility.AccessibleRole.TABLE"},
      {"JList", "javax.accessibility.AccessibleRole.LIST"},
      {"JTree", "javax.accessibility.AccessibleRole.TREE"},
      {"JSplitPane", "javax.accessibility.AccessibleRole.SPLIT_PANE"},
      {"JViewport", "javax.accessibility.AccessibleRole.VIEWPORT"},
      {"JPopupMenu", "javax.accessibility.AccessibleRole.POPUP_MENU"},
      {"JPanel", "javax.accessibility.AccessibleRole.PANEL"},
      {"JMenuBar", "javax.accessibility.AccessibleRole.MENU_BAR"},
      {"JComboBox", "javax.accessibility.AccessibleRole.COMBO_BOX"},
  };

  for (size_t i = 0; i < sizeof roles / sizeof *roles; i++) {
    if (!strcmp(kind, roles[i].kind)) {
      Name *role = sdk_descriptor(j, roles[i].key);
      if (!role) {
        error(j, "missing Swing accessibility role");
      }
      return role->type;
    }
  }
  return NULL;
}

static const char *swing_constructor(Java *j, const char *owner, Lexer look) {
  if (token_take(&look, "[") && token_take(&look, "]") && token_is(&look, "{")) {
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    j->swing = 1;
    array_initializer(j, owner);
    return format(j, "%s[]", owner);
  }
  if (token_take(&look, "<")) {
    if (!token_is(&look, ">") && !token_take(&look, "String") &&
        !token_take(&look, "Object")) {
      return NULL;
    }
    if (!token_take(&look, ">")) {
      return NULL;
    }
  }
  if (!token_is(&look, "(") || swing_type(j, owner) != 2) {
    return NULL;
  }
  while (j->l.token.start < look.token.start) {
    next(j);
  }
  j->swing = 1;
  const char *storage = swing_storage(j, owner);
  if (!strcmp(storage, "$SynthContext")) {
    j->synth = 1;
  }
  if (!strcmp(storage, "$AColor")) {
    expect(j, "(");
    size_t start = j->length;
    int normalized = 0;
    do {
      const char *kind = operation(j, 2);
      if (!strcmp(kind, "float")) {
        normalized = 1;
      }
      if (!token_is(&j->l, ",")) {
        break;
      }
      write_word(j, ",");
      next(j);
    } while (1);
    expect(j, ")");
    wrap(j, start, normalized ? "$normalizedColor(" : "$resourceColor(", ")");
    return owner;
  }
  if (!strcmp(storage, "$AFont")) {
    write_word(j, "$resourceFont");
    arguments(j);
    return owner;
  }
  write_word(j, format(j, "new %s", storage));
  if (!strcmp(storage, "$UIBorder") || !strcmp(storage, "$LookValue")) {
    argument_list(j, format(j, "'%s'", owner + 17));
  } else if (!strcmp(storage, "$CellRenderer")) {
    argument_list(j, format(j, "'%s'", owner + 12));
  } else if (!strcmp(storage, "$MultiUIDelegate")) {
    j->multi_ui = 1;
    argument_list(j, class_object(j, owner));
  } else if (!strcmp(storage, "$UIDelegate")) {
    argument_list(j, class_object(j, owner));
  } else if (!strcmp(storage, "$PlafIcon")) {
    argument_list(j, format(j, "'%s'", strrchr(owner, '.') + 1));
  } else if (!strcmp(storage, "$BoxLayout")) {
    argument_list(j, format(j, "'%s'", owner + 12));
  } else if (!strcmp(storage, "$FieldFormatter")) {
    argument_list(j, format(j, "'%s'", owner + 17));
  } else if (!strcmp(storage, "$TextAction")) {
    argument_list(j, strstr(owner, "InsertTabAction")       ? "'insert-tab'"
                     : strstr(owner, "InsertBreakAction")   ? "'insert-break'"
                     : strstr(owner, "InsertContentAction") ? "'insert-content'"
                                                            : "'default-typed'");
  } else if (!strcmp(storage, "$MetalTheme")) {
    argument_list(j, !strcmp(owner, "javax.swing.plaf.metal.OceanTheme") ? "true"
                                                                         : "false");
  } else if (!strcmp(storage, "$Box")) {
    argument_list(j, "'Dimension'");
  } else if (!strcmp(storage, "$Border") && plaf_storage(j, owner)) {
    argument_list(j, strlen(owner) == 33
                         ? "'Delegate'"
                         : format(j, "'%.*s'", (int)strlen(owner) - 44, owner + 34));
  } else if (!strcmp(storage, "$Edit")) {
    argument_list(j, format(j, "'%s'", owner + 17));
  } else if (!strcmp(storage, "$SpinnerModel")) {
    argument_list(j, !strcmp(owner, "javax.swing.SpinnerListModel") ? "true" : "false");
  } else if (edit_type(owner) || swing_value_type(j, owner)) {
    arguments(j);
  } else if (border_type(owner)) {
    argument_list(j, format(j, "'%s'", owner + 19));
  } else if (!strcmp(storage, "$ButtonGroup") || !strcmp(storage, "$ListSelection") ||
             !strncmp(storage, "$Table", 6)) {
    arguments(j);
  } else {
    if (!strcmp(owner, "javax.swing.JEditorPane") ||
        !strcmp(owner, "javax.swing.JTextPane")) {
      enable_styles(j);
      argument_list(j,
                    format(j, "'%s',new $EditorKit(%s)", owner + 12,
                           !strcmp(owner, "javax.swing.JTextPane") ? "true" : "false"));
    } else if (!strcmp(owner, "javax.swing.JFormattedTextField") ||
               !strcmp(owner, "javax.swing.JTextArea") ||
               !strcmp(owner, "javax.swing.JTextField") ||
               !strcmp(owner, "javax.swing.JPasswordField")) {
      j->swing_text = 1;
      argument_list(j, format(j, "'%s',new $PlainDoc()", owner + 12));
    } else if (!strcmp(owner, "javax.swing.JTree")) {
      j->trees = 1;
      argument_list(j, "'JTree',new $TreeView()");
    } else {
      argument_list(j, format(j, "'%s'", owner + 12));
    }
    const char *ui = default_ui_class(j, owner);
    if (ui) {
      write_word(j, format(j, ".withUIClass(%s)", ui));
    }
    const char *role = swing_role(j, owner + 12);
    if (role) {
      write_word(j, format(j, ".withRole(%s)", role));
    }
  }
  return owner;
}

static const char swing_support[] =
#include "component_keys.h"
    "class $EditEvent {source:any;edit:any;constructor(s:any,e:any){if(s===null)throw "
    "new "
    "Error('IllegalArgumentException');this.source=s;this.edit=e;}getSource(){return "
    "this.source;}getEdit(){return this.edit;}} "
    "class $Edit { "
    "manager:boolean;compound:boolean;open:boolean;done=true;alive=true;items:any[]=[];"
    "cursor=0;limit=100; "
    "constructor(kind:string){this.manager=kind==='UndoManager';this.compound=kind!=='"
    "AbstractUndoableEdit';this.open=this.compound;} "
    "isInProgress(){return this.open;}getLimit(){return "
    "this.limit;}setLimit(n:number){if(!this.open)throw new "
    "Error('RuntimeException');this.limit=n;this.trim();} "
    "forget(start:number,n:number){for(let "
    "i=start+n-1;i>=start;i--)this.items[i].die();this.items.splice(start,n);this."
    "cursor-=Math.max(0,Math.min(n,this.cursor-start));} "
    "trim(){const n=this.items.length;if(this.limit<0||n<=this.limit)return;const "
    "start=Math.max(0,Math.min(n-this.limit,this.cursor-1-Math.floor(this.limit/"
    "2)+(this.limit%2===0?1:0)));this.forget(start+this.limit,n-start-this.limit);this."
    "forget(0,start);} "
    "discardAllEdits(){this.forget(0,this.items.length);} "
    "end(){if(this.manager)this.forget(this.cursor,this.items.length-this.cursor);this."
    "open=false;} "
    "addEdit(e:any):boolean{if(!this.open)return "
    "false;if(this.manager)this.forget(this.cursor,this.items.length-this.cursor);"
    "const "
    "last=this.items.length?this.items[this.items.length-1]:null;if(last===null||!last."
    "addEdit(e)){if(last!==null&&e.replaceEdit(last))this.items.pop();this.items.push("
    "e);}this.cursor=this.items.length;if(this.manager)this.trim();return true;} "
    "replaceEdit(e:any){return "
    "false;}undoableEditHappened(e:any){this.addEdit(e.getEdit());} "
    "isSignificant():boolean{if(!this.compound)return true;for(let "
    "i=0;i<this.items.length;i++)if(this.items[i].isSignificant())return true;return "
    "false;} "
    "die(){for(let "
    "i=this.items.length-1;i>=0;i--)this.items[i].die();this.alive=false;} "
    "nextEdit(redo:boolean):any{for(let "
    "i=redo?this.cursor:this.cursor-1;i>=0&&i<this.items.length;i+=redo?1:-1)if(this."
    "items[i].isSignificant())return this.items[i];return null;} "
    "canUndo():boolean{if(this.manager&&this.open){const e=this.nextEdit(false);return "
    "e!==null&&e.canUndo();}return !this.open&&this.alive&&this.done;} "
    "canRedo():boolean{if(this.manager&&this.open){const e=this.nextEdit(true);return "
    "e!==null&&e.canRedo();}return !this.open&&this.alive&&!this.done;} "
    "undo():void{if(!this.canUndo())throw new "
    "Error('CannotUndoException');if(this.manager&&this.open){const "
    "target=this.nextEdit(false);while(this.cursor>0){this.cursor--;const "
    "child=this.items[this.cursor];child.undo();if(child===target)break;}}else{this."
    "done=false;for(let i=this.items.length-1;i>=0;i--)this.items[i].undo();}} "
    "redo():void{if(!this.canRedo())throw new "
    "Error('CannotRedoException');if(this.manager&&this.open){const "
    "target=this.nextEdit(true);while(this.cursor<this.items.length){const "
    "child=this.items[this.cursor];this.cursor++;child.redo();if(child===target)break;}"
    "}else{this.done=true;for(let i=0;i<this.items.length;i++)this.items[i].redo();}} "
    "canUndoOrRedo(){return "
    "this.cursor===this.items.length?this.canUndo():this.canRedo();}undoOrRedo(){if("
    "this.cursor===this.items.length)this.undo();else this.redo();} "
    "getPresentationName():string{return "
    "this.items.length?this.items[this.items.length-1].getPresentationName():'';} "
    "caption(redo:boolean):string{const "
    "e=this.open&&this.manager?this.nextEdit(redo):this.items.length?this.items[this."
    "items.length-1]:null;if(e!==null)return "
    "redo?e.getRedoPresentationName():e.getUndoPresentationName();return "
    "redo?'Redo':'Undo';} "
    "getUndoPresentationName(){return "
    "this.caption(false);}getRedoPresentationName(){return "
    "this.caption(true);}getUndoOrRedoPresentationName(){return "
    "this.caption(this.cursor!==this.items.length);}} "
    "class $EditSupport "
    "{source:any;level=0;group:any=null;listeners:any[]=[];constructor(s:any=null){"
    "this.source=s===null?this:s;} "
    "getUpdateLevel(){return "
    "this.level;}beginUpdate(){if(this.level===0)this.group=new "
    "$Edit('CompoundEdit');this.level++;}endUpdate(){this.level--;if(this.level===0){"
    "this.group.end();const g=this.group;this.group=null;this.postEdit(g);}} "
    "addUndoableEditListener(f:any){this.listeners.push(f);}removeUndoableEditListener("
    "f:any){const "
    "i=this.listeners.indexOf(f);if(i>=0)this.listeners.splice(i,1);}"
    "getUndoableEditListeners():any[]{return this.listeners.slice();} "
    "postEdit(e:any){if(this.level!==0){this.group.addEdit(e);return;}const event=new "
    "$EditEvent(this.source,e);const list=this.listeners.slice();for(let "
    "i=0;i<list.length;i++)list[i].undoableEditHappened(event);}} "
    "class $Border { "
    "k:string;icon:any=null;pad=new "
    "$Insets(0,0,0,0);mode=0;color:any=null;other:any=null;hi:any=null;lo:any=null;"
    "inside:any=null;outside:any=null;round=false;stroke:any=null;title:any='';font:"
    "any=null;position=0;align=4; "
    "constructor(k:string,...a:any[]){this.k=k; "
    "if(k==='Delegate'){if(a[0]===null)throw new "
    "Error('IllegalArgumentException');this.inside=a[0];}else "
    "if(k==='LineBorder'){this.color=a[0];this.uniform(a.length>1?a[1]:1);this.round=a."
    "length>2&&a[2];} "
    "else if(k==='EmptyBorder'||k==='MatteBorder'){if(k==='MatteBorder'){const "
    "item=a.pop();if(item!==null&&typeof "
    "item.getIconWidth==='function'){this.icon=item;if(!a.length){const "
    "w=item.getIconWidth();const h=item.getIconHeight();this.pad.set(h,w,h,w);}}else "
    "this.color=item;}if(a.length===1){const "
    "i=a[0];this.pad.set(i.top,i.left,i.bottom,i.right);}else "
    "if(a.length===4)this.pad.set(a[0],a[1],a[2],a[3]);} "
    "else if(k==='StrokeBorder'){if(a[0]===null)throw new "
    "Error('NullPointerException');this.stroke=a[0];this.uniform(Math.ceil(this.stroke."
    "getLineWidth()));if(a.length>1)this.color=a[1];} "
    "else "
    "if(k==='EtchedBorder'){this.uniform(2);this.mode=a.length===1||a.length===3?a."
    "shift():1;if(a.length){this.hi=a[0];this.lo=a[1];}} "
    "else "
    "if(k==='BevelBorder'||k==='SoftBevelBorder'){this.uniform(k==='BevelBorder'?2:3);"
    "this.mode=a[0];if(a.length===3){this.hi=a[1].brighter();this.color=a[1];this.lo=a["
    "2];this.other=a[2].brighter();}else "
    "if(a.length===5){this.hi=a[1];this.color=a[2];this.lo=a[3];this.other=a[4];}} "
    "else if(k==='CompoundBorder'){if(a.length){this.outside=a[0];this.inside=a[1];}} "
    "else if(k==='TitledBorder'){if(typeof "
    "a[0]==='string')this.title=a[0];else{this.inside=a[0];if(a.length>1)this.title=a["
    "1];if(a.length>3){this.setTitleJustification(a[2]);this.setTitlePosition(a[3]);}"
    "if(a.length>4)this.font=a[4];if(a.length>5)this.color=a[5];}}} "
    "uniform(n:number){this.pad.set(n,n,n,n);} "
    "getBorderInsets(c:any=null,out:any=null):any{const d=out===null?new "
    "$Insets(0,0,0,0):out;const "
    "p=this.pad;if(this.k==='Delegate')return "
    "this.inside.getBorderInsets(c);d.set(p.top,p.left,p.bottom,p.right);if(this.k==='"
    "CompoundBorder'){"
    "const parts=[this.outside,this.inside];for(let i=0;i<2;i++){const "
    "b=parts[i];if(b!==null){const "
    "x=b.getBorderInsets(c);d.top+=x.top;d.left+=x.left;d.bottom+=x.bottom;d.right+=x."
    "right;}}}else "
    "if(this.k==='TitledBorder'){if(this.title!==null&&this.title.length)throw new "
    "Error('Titled border needs font "
    "metrics');if(this.inside!==null)this.inside.getBorderInsets(c,d);}return d;} "
    "getInteriorRectangle(c:any,x:number,y:number,w:number,h:number){const "
    "p=this.getBorderInsets(c);return new "
    "$Box('Rectangle',x+p.left,y+p.top,w-p.left-p.right,h-p.top-p.bottom);} "
    "isBorderOpaque():boolean{if(this.k==='Delegate')return "
    "this.inside.isBorderOpaque();if(this.k==='CompoundBorder')return "
    "(this.outside===null||this.outside.isBorderOpaque())&&(this.inside===null||this."
    "inside.isBorderOpaque());return "
    "this.k==='BevelBorder'||this.k==='EtchedBorder'||(this.k==='LineBorder'&&!this."
    "round)||(this.k==='MatteBorder'&&this.color!==null);} "
    "getLineColor(){return this.color;}getRoundedCorners(){return "
    "this.round;}getThickness(){return this.pad.top;}getMatteColor(){return "
    "this.color;}getTileIcon():any{return this.icon;} "
    "getInsideBorder(){return this.inside;}getOutsideBorder(){return "
    "this.outside;}getStroke(){return this.stroke;}getPaint(){return this.color;} "
    "getBevelType(){return this.mode;}getEtchType(){return this.mode;} "
    "getHighlightColor(c:any=null):any{return "
    "this.hi===null&&c!==null?c.getBackground().brighter():this.hi;} "
    "getShadowColor(c:any=null):any{return "
    "this.lo===null&&c!==null?c.getBackground().darker():this.lo;} "
    "getHighlightInnerColor(c:any=null):any{return "
    "this.color===null&&c!==null?c.getBackground().brighter():this.color;} "
    "getHighlightOuterColor(c:any=null):any{return "
    "this.hi===null&&c!==null?c.getBackground().brighter().brighter():this.hi;} "
    "getShadowInnerColor(c:any=null):any{return "
    "this.other===null&&c!==null?c.getBackground().darker():this.other;} "
    "getShadowOuterColor(c:any=null):any{return "
    "this.lo===null&&c!==null?c.getBackground().darker().darker():this.lo;} "
    "getTitle(){return this.title;}setTitle(t:any){this.title=t;}getBorder(){return "
    "this.inside;}setBorder(b:any){this.inside=b;} "
    "getTitlePosition(){return "
    "this.position;}setTitlePosition(p:number){if(p<0||p>6)throw new "
    "Error('IllegalArgumentException');this.position=p;} "
    "getTitleJustification(){return "
    "this.align;}setTitleJustification(p:number){if(p<0||p>5)throw new "
    "Error('IllegalArgumentException');this.align=p;} "
    "getTitleFont(){return "
    "this.font;}setTitleFont(f:any){this.font=f;}getTitleColor(){return "
    "this.color;}setTitleColor(c:any){this.color=c;}} "
    "class $ListData { "
    "items:any[]=[];limit=10;choice:any=null;combo:boolean; "
    "constructor(k:string,values:any=null){this.combo=k==='DefaultComboBoxModel';if("
    "values!==null){this.items=Array.isArray(values)?values.slice():values.toArray();"
    "this.limit=this.items.length;if(this.combo&&this.items.length)this.choice=this."
    "items[0];}} "
    "getSize(){return this.items.length;}size(){return "
    "this.items.length;}capacity(){return this.limit;} "
    "ensureCapacity(n:number){if(n>this.limit)this.limit=n>this.limit*2?n:this.limit*2;"
    "} "
    "trimToSize(){this.limit=this.items.length;}isEmpty(){return "
    "this.items.length===0;} "
    "check(i:number){if(i<0||i>=this.items.length)throw new "
    "Error('ArrayIndexOutOfBoundsException');} "
    "get(i:number):any{this.check(i);return "
    "this.items[i];}elementAt(i:number):any{return this.get(i);} "
    "getElementAt(i:number):any{if(this.combo&&(i<0||i>=this.items.length))return "
    "null;return this.get(i);} "
    "firstElement():any{if(this.isEmpty())throw new "
    "Error('NoSuchElementException');return this.items[0];} "
    "lastElement():any{if(this.isEmpty())throw new "
    "Error('NoSuchElementException');return this.items[this.items.length-1];} "
    "set(i:number,v:any):any{const old=this.get(i);this.items[i]=v;return old;} "
    "setElementAt(v:any,i:number){this.set(i,v);} "
    "setSize(n:number){if(n<0)throw new "
    "Error('ArrayIndexOutOfBoundsException');this.ensureCapacity(n);while(this.items."
    "length<n)this.items.push(null);this.items.length=n;} "
    "indexOf(v:any,i:number=0){if(i<0)throw new "
    "Error('ArrayIndexOutOfBoundsException');return this.items.indexOf(v,i);} "
    "getIndexOf(v:any){return this.indexOf(v);}contains(v:any){return "
    "this.indexOf(v)!==-1;} "
    "lastIndexOf(v:any,i:number=this.items.length-1){if(i>=this.items.length)throw new "
    "Error('IndexOutOfBoundsException');for(let "
    "at=i;at>=0;at--)if(this.items[at]===v)return at;return -1;} "
    "add(i:number,v:any){if(i<0||i>this.items.length)throw new "
    "Error('ArrayIndexOutOfBoundsException');this.ensureCapacity(this.items.length+1);"
    "this.items.splice(i,0,v);} "
    "addElement(v:any){this.add(this.items.length,v);if(this.combo&&this.items.length=="
    "=1&&this.choice===null)this.choice=v;} "
    "insertElementAt(v:any,i:number){this.add(i,v);} "
    "addAll(a:any,b:any=null){const i=typeof a==='number'?a:this.items.length;const "
    "values=typeof a==='number'?b:a;if(i<0||i>this.items.length)throw new "
    "Error('IndexOutOfBoundsException');const "
    "n=values.size();this.ensureCapacity(this.items.length+n);for(let "
    "k=0;k<n;k++)this.add(i+k,values.get(k));} "
    "remove(i:number):any{const "
    "old=this.get(i);if(this.combo&&this.choice===old)this.choice=i>0?this.items[i-1]:"
    "this.items.length>1?this.items[1]:null;this.items.splice(i,1);return old;} "
    "removeElementAt(i:number){this.remove(i);} "
    "removeElement(v:any){const i=this.indexOf(v);if(i<0)return "
    "false;this.remove(i);return true;} "
    "removeRange(a:number,b:number){if(a>b)throw new "
    "Error('IllegalArgumentException');this.check(a);this.check(b);this.items.splice(a,"
    "b-a+1);} "
    "clear(){this.items.length=0;this.choice=null;}removeAllElements(){this.clear();} "
    "getSelectedItem():any{return this.choice;}setSelectedItem(v:any){this.choice=v;} "
    "toArray():any[]{return "
    "this.items.slice();}copyInto(a:any[]){if(a.length<this.items.length)throw new "
    "Error('ArrayIndexOutOfBoundsException');for(let "
    "i=0;i<this.items.length;i++)a[i]=this.items[i];} "
    "elements():any{let p=0;const vs=this.items;return "
    "{hasMoreElements:()=>p<vs.length,nextElement:()=>{if(p>=vs.length)throw new "
    "Error('NoSuchElementException');return vs[p++];}};} "
    "toString():string{let s='[';for(let i=0;i<this.items.length;i++)s+=(i?', "
    "':'')+String(this.items[i]);return s+']';} "
    "} "
#include "swing_caret.h"
    "class $ListSelection { "
#include "swing_list_events.h"
    "indices:number[]=[];anchor=-1;lead=-1;mode=2;adjust=false;notify=true; "
    "setSelectionMode(m:number){if(m<0||m>2)throw new "
    "Error('IllegalArgumentException');this.mode=m;if(m===0&&this.indices.length>1)"
    "this.setSelectionInterval(this.indices[0],this.indices[0]);if(m===1){let "
    "n=1;while(n<this.indices.length&&this.indices[n]===this.indices[n-1]+1)n++;if(n<"
    "this.indices.length)this.indices.length=n;}} "
    "getSelectionMode(){return "
    "this.mode;}getValueIsAdjusting(){"
    "return this.adjust;} "
    "setLeadAnchorNotificationEnabled(b:boolean){this.notify=b;}"
    "isLeadAnchorNotificationEnabled(){return this.notify;} "
    "getMinSelectionIndex(){return "
    "this.indices.length?this.indices[0]:-1;}getMaxSelectionIndex(){return "
    "this.indices.length?this.indices[this.indices.length-1]:-1;} "
    "getAnchorSelectionIndex(){return this.anchor;}getLeadSelectionIndex(){return "
    "this.lead;} "
    "setAnchorSelectionIndex(i:number){this.anchor=i;}moveLeadSelectionIndex(i:number){"
    "if(i!==-1||this.anchor===-1)this.lead=i;} "
    "setLeadSelectionIndex(i:number){if(this.anchor===-1||i===-1){this."
    "moveLeadSelectionIndex(i);return;}const "
    "active=this.isSelectedIndex(this.anchor);const a=this.anchor;const "
    "l=this.lead;if(active){this.removeSelectionInterval(a,l);this."
    "addSelectionInterval(a,i);}else{this.addSelectionInterval(a,l);this."
    "removeSelectionInterval(a,i);}} "
    "getSelectedIndices(){return this.indices.slice();}getSelectedItemsCount(){return "
    "this.indices.length;}isSelectedIndex(i:number){return "
    "this.indices.indexOf(i)>=0;}isSelectionEmpty(){return !this.indices.length;} "
    "extendRange(a:number,b:number){if(a===-1||b===-1)return;if(a<0||b<0)"
    "throw new "
    "Error('IndexOutOfBoundsException');if(this.mode===0){a=b;this.indices.length=0;}"
    "this.anchor=a;this.lead=b;const "
    "lo=Math.min(a,b),hi=Math.max(a,b);if(this.mode===1&&(lo>this.getMaxSelectionIndex("
    ")+1||hi<this.getMinSelectionIndex()-1))this.indices.length=0;let "
    "at=0;while(at<this.indices.length&&this.indices[at]<lo)at++;for(let "
    "i=lo;i<=hi;i++){if(this.indices[at]!==i)this.indices.splice(at,0,i);at++;}} "
    "subtractRange(a:number,b:number){if(a===-1||b===-1)return;this.anchor=a;"
    "this.lead=b;const lo=Math.min(a,b);let "
    "hi=Math.max(a,b);if(this.mode!==2&&this.getMinSelectionIndex()<lo)hi=this."
    "getMaxSelectionIndex();for(let "
    "i=this.indices.length-1;i>=0;i--)if(this.indices[i]>=lo&&this.indices[i]<=hi)this."
    "indices.splice(i,1);} "
    "insertIndexInterval(i:number,n:number,before:boolean){const at=before?i:i+1;const "
    "active=this.mode!==0&&this.isSelectedIndex(i);for(let "
    "k=0;k<this.indices.length;k++)if(this.indices[k]>=at)this.indices[k]+=n;if(active&"
    "&n>0){const "
    "a=this.anchor,l=this.lead;this.addSelectionInterval(at,at+n-1);this.anchor=a;this."
    "lead=l;}if(this.anchor>=at)this.anchor+=n;if(this.lead>=at)this.lead+=n;} "
    "removeIndexInterval(a:number,b:number){const "
    "lo=Math.min(a,b),hi=Math.max(a,b);const n=hi-lo+1;for(let "
    "i=this.indices.length-1;i>=0;i--){if(this.indices[i]>hi)this.indices[i]-=n;else "
    "if(this.indices[i]>=lo)this.indices.splice(i,1);}if(this.anchor>=lo)this.anchor="
    "this.anchor>hi?this.anchor-n:lo-1;if(this.lead>=lo)this.lead=this.lead>hi?this."
    "lead-n:lo-1;} "
    "} "
#include "table_events.h"
    "class $TableColumn { "
    "index:number; width:number; preferred:number; min:number; max=2147483647; "
    "resizable=true;header:any=null;id:any=null; "
    "constructor(i:number=0,w:number=75){this.index=i;this.width=Math.max(0,w);this."
    "preferred=this.width;this.min=Math.min(15,this.width);} "
    "getModelIndex(){return this.index;}setModelIndex(n:number){this.index=n;} "
    "getHeaderValue(){return this.header;}setHeaderValue(v:any){this.header=v;} "
    "getIdentifier(){return "
    "this.id===null?this.header:this.id;}setIdentifier(v:any){this.id=v;} "
    "getResizable(){return this.resizable;}setResizable(v:boolean){this.resizable=v;} "
    "clamp(n:number){return Math.min(this.max,Math.max(this.min,n));} "
    "getWidth(){return this.width;}setWidth(n:number){this.width=this.clamp(n);} "
    "getPreferredWidth(){return "
    "this.preferred;}setPreferredWidth(n:number){this.preferred=this.clamp(n);} "
    "getMaxWidth(){return "
    "this.max;}setMaxWidth(n:number){this.max=Math.max(this.min,n);this.setWidth(this."
    "width);this.setPreferredWidth(this.preferred);} "
    "getMinWidth(){return "
    "this.min;}setMinWidth(n:number){this.min=Math.max(0,Math.min(this.max,n));this."
    "setWidth(this.width);this.setPreferredWidth(this.preferred);} "
    "} "
    "class $TableColumns { "
    "columns:any[]=[];margin=1;allowed=false;selection:any=new $ListSelection(); "
    "getColumnCount(){return this.columns.length;} "
    "getColumn(i:number):any{if(i<0||i>=this.columns.length)throw new "
    "Error('ArrayIndexOutOfBoundsException');return this.columns[i];} "
    "addColumn(c:any){if(c===null)throw new "
    "Error('IllegalArgumentException');this.columns.push(c);} "
    "removeColumn(c:any){const "
    "i=this.columns.indexOf(c);if(i>=0){this.columns.splice(i,1);this.selection."
    "removeIndexInterval(i,i);}} "
    "moveColumn(i:number,j:number){if(i<0||j<0||i>=this.columns.length||j>=this."
    "columns.length)throw new Error('IllegalArgumentException');if(i===j)return;const "
    "c=this.columns[i];this.columns.splice(i,1);this.columns.splice(j,0,c);const "
    "s=this.selection;const "
    "active=s.isSelectedIndex(i);s.removeIndexInterval(i,i);s.insertIndexInterval(j,1,"
    "true);if(active)s.addSelectionInterval(j,j);else s.removeSelectionInterval(j,j);} "
    "getColumnIndex(v:any){if(v!==null)for(let "
    "i=0;i<this.columns.length;i++)if(this.columns[i].getIdentifier()===v)return "
    "i;throw new Error('IllegalArgumentException');} "
    "getColumnIndexAtX(x:number){if(x<0)return -1;for(let "
    "i=0;i<this.columns.length;i++){x-=this.columns[i].getWidth();if(x<0)return "
    "i;}return -1;} "
    "getTotalColumnWidth(){let n=0;for(let "
    "i=0;i<this.columns.length;i++)n+=this.columns[i].getWidth();return n;} "
    "getColumnMargin(){return this.margin;}setColumnMargin(n:number){this.margin=n;} "
    "getColumnSelectionAllowed(){return "
    "this.allowed;}setColumnSelectionAllowed(v:boolean){this.allowed=v;} "
    "getSelectionModel():any{return "
    "this.selection;}setSelectionModel(s:any){if(s===null)throw new "
    "Error('IllegalArgumentException');this.selection=s;} "
    "getSelectedColumns():number[]{return "
    "this.selection.getSelectedIndices();}getSelectedColumnCount():number{return "
    "this.selection.getSelectedItemsCount();} "
    "getColumns():any{let i=0;const a=this.columns;return "
    "{hasMoreElements:()=>i<a.length,nextElement:()=>{if(i>=a.length)throw new "
    "Error('NoSuchElementException');return a[i++];}};} "
    "} "
    "class $TableData { "
#include "table_notify.h"
    "names:any[]=[];rows:any[]=[];views:any[]=[]; "
    "constructor(a:any=0,b:any=0){if(typeof b==='number'){if(typeof "
    "a==='number'){this.setColumnCount(b);this.setRowCount(a);}else{this."
    "setColumnIdentifiers(a);this.setRowCount(b);}}else this.setDataVector(a,b);} "
    "array(v:any):any[]{return v===null?[]:Array.isArray(v)?v.slice():v.toArray();} "
    "fit(row:any[],n:number){if(n<0)throw new "
    "Error('ArrayIndexOutOfBoundsException');while(row.length<n)row.push(null);row."
    "length=n;} "
    "shape(){for(let "
    "i=0;i<this.rows.length;i++)this.fit(this.rows[i],this.names.length);this."
    "fireTableStructureChanged();} "
    "getRowCount(){return this.rows.length;}getColumnCount(){return "
    "this.names.length;} "
    "setColumnCount(n:number){this.fit(this.names,n);this.shape();} "
    "setColumnIdentifiers(v:any){this.names=this.array(v);this.shape();} "
    "setDataVector(v:any,h:any){const a=this.array(v);this.rows=[];for(let "
    "i=0;i<a.length;i++)this.rows.push(this.array(a[i]));this.setColumnIdentifiers(h);}"
    " "
    "getColumnName(i:number):string{if(i<0)throw new "
    "Error('ArrayIndexOutOfBoundsException');if(i<this.names.length&&this.names[i]!=="
    "null)return String(this.names[i]);let "
    "s='';while(i>=0){s='ABCDEFGHIJKLMNOPQRSTUVWXYZ'.charAt(i%26)+s;i=Math.floor(i/"
    "26)-1;}return s;} "
    "findColumn(name:string){for(let "
    "i=0;i<this.names.length;i++)if(this.getColumnName(i)===name)return i;return -1;} "
    "setRowCount(n:number){if(n<0)throw new "
    "Error('ArrayIndexOutOfBoundsException');const "
    "old=this.rows.length;while(this.rows.length<n){const "
    "row:any[]=[];this.fit(row,this.names.length);this.rows.push(row);}this.rows."
    "length=n;if(n<old)this.shift(n,old-n,false);else "
    "if(n>old)this.shift(old,n-old,true);} "
    "setNumRows(n:number){this.setRowCount(n);} "
    "shift(i:number,n:number,insert:boolean){if(insert)this.fireTableRowsInserted(i,i+"
    "n-1);else this.fireTableRowsDeleted(i,i+n-1);} "
    "addColumn(name:any,values:any=null){const a=this.array(values);const "
    "j=this.names.length;this.names.push(name);if(a.length>this.rows.length)this."
    "setRowCount(a.length);for(let "
    "i=0;i<a.length;i++)this.rows[i][j]=a[i];this.shape();} "
    "row(i:number):any[]{if(i<0||i>=this.rows.length)throw new "
    "Error('ArrayIndexOutOfBoundsException');return this.rows[i];} "
    "insertRow(i:number,v:any){if(i<0||i>this.rows.length)throw new "
    "Error('ArrayIndexOutOfBoundsException');const "
    "row=this.array(v);this.fit(row,this.names.length);this.rows.splice(i,0,row);this."
    "shift(i,1,true);} "
    "addRow(v:any){this.insertRow(this.rows.length,v);} "
    "removeRow(i:number){this.row(i);this.rows.splice(i,1);this.shift(i,1,false);} "
    "moveRow(a:number,b:number,to:number){this.row(a);this.row(b);this.row(to);this."
    "row(to+b-a);const part=this.rows.splice(a,b-a+1);for(let "
    "i=0;i<part.length;i++)this.rows.splice(to+i,0,part[i]);this.fireTableRowsUpdated("
    "Math.min(a,to),Math.max(b,to+b-a));} "
    "getValueAt(i:number,j:number):any{const "
    "row=this.row(i);if(j<0||j>=row.length)throw new "
    "Error('ArrayIndexOutOfBoundsException');return row[j];} "
    "setValueAt(v:any,i:number,j:number){this.getValueAt(i,j);this.rows[i][j]=v;this."
    "fireTableCellUpdated(i,j);} "
    "isCellEditable(i:number,j:number){return true;} "
    "} "
    "class $SwingAccess { "
    "owner:any;name:any=null;description:any=null;parent:any=null; "
    "constructor(owner:any){this.owner=owner;} "
    "getAccessibleName():any{const c=this.owner;if(this.name!==null)return "
    "this.name;const n=c.getClientProperty('AccessibleName');if(n!==null)return "
    "n;if(this.button()||c.kind==='JLabel')return c.text;return null;} "
    "setAccessibleName(n:any){this.name=n;} "
    "getAccessibleDescription():any{if(this.description!==null)return "
    "this.description;const "
    "v=this.owner.getClientProperty('AccessibleDescription');return "
    "v===null?this.owner.ToolTipText:v;} "
    "setAccessibleDescription(d:any){this.description=d;} "
    "getAccessibleRole():any{return this.owner.role;} "
    "getAccessibleParent():any{return "
    "this.parent===null?this.owner.parent:this.parent;} "
    "setAccessibleParent(p:any){this.parent=p;} "
    "getAccessibleIndexInParent():number{const p=this.getAccessibleParent();return "
    "p===null?-1:p.children.indexOf(this.owner);} "
    "children():any[]{const c=this.owner;return "
    "c.kind==='JMenu'?c.getMenuComponents():c.children;} "
    "getAccessibleChildrenCount():number{return this.children().length;} "
    "getAccessibleChild(i:number):any{const a=this.children();return "
    "i<0||i>=a.length?null:a[i];} "
    "getAccessibleComponent():any{return this;} "
    "isEnabled(){return "
    "this.owner.isEnabled();}setEnabled(b:boolean){this.owner.setEnabled(b);} "
    "isVisible(){return "
    "this.owner.isVisible();}setVisible(b:boolean){this.owner.setVisible(b);} "
    "isFocusTraversable(){return this.owner.isFocusable();} "
    "contains(p:any){return this.owner.contains(p.x,p.y);} "
    "setLocation(p:any){this.owner.setLocation(p.x,p.y);}setSize(d:any){this.owner."
    "setSize(d.width,d.height);} "
    "setBounds(r:any){this.owner.setBounds(r.x,r.y,r.width,r.height);} "
    "getForeground():any{return "
    "this.owner.getForeground();}setForeground(v:any){this.owner.setForeground(v);} "
    "getBackground():any{return "
    "this.owner.getBackground();}setBackground(v:any){this.owner.setBackground(v);} "
    "getFont():any{return this.owner.getFont();}setFont(v:any){this.owner.setFont(v);} "
    "getLocation(){return this.owner.getLocation();}getSize(){return "
    "this.owner.getSize();}getBounds(){return this.owner.getBounds();} "
    "button(){return "
    "['JButton','JToggleButton','JRadioButton','JCheckBox','JMenu','JMenuItem','"
    "JRadioButtonMenuItem','JCheckBoxMenuItem'].indexOf(this.owner.kind)>=0;} "
    "getAccessibleValue():any{const k=this.owner.kind;return "
    "this.button()||k==='JSlider'||k==='JProgressBar'||k==='JScrollBar'?this:null;} "
    "getCurrentAccessibleValue():number{return "
    "this.button()?(this.owner.isSelected()?1:0):this.owner.getValue();} "
    "getMinimumAccessibleValue():number{return "
    "this.button()?0:this.owner.getMinimum();} "
    "getMaximumAccessibleValue():number{return "
    "this.button()?1:this.owner.getMaximum()-this.owner.getExtent();} "
    "setCurrentAccessibleValue(n:any):boolean{if(n===null)return "
    "false;if(this.button())this.owner.setSelected(n!==0);else "
    "this.owner.setValue(Math.trunc(n));return true;} "
    "getAccessibleAction():any{return "
    "this.button()||this.owner.kind==='JSlider'?this:null;} "
    "getAccessibleActionCount(){return this.owner.kind==='JSlider'?2:1;} "
    "getAccessibleActionDescription(i:number):any{if(i<0||i>=this."
    "getAccessibleActionCount())return null;return "
    "this.button()?'click':i===0?'increment':'decrement';} "
    "doAccessibleAction(i:number):boolean{if(i<0||i>=this.getAccessibleActionCount())"
    "return false;const "
    "c=this.owner;if(c.kind==='JSlider')c.setValue(c.getValue()+(i===0?1:-1));else "
    "if(c.isEnabled()&&['JToggleButton','JRadioButton','JCheckBox','JCheckBoxMenuItem',"
    "'JRadioButtonMenuItem'].indexOf(c.kind)>=0)c.setSelected(!c.isSelected());return "
    "true;} "
    "getAccessibleText():any{const k=this.owner.kind;return "
    "k==='JTextArea'||k==='JTextField'||k==='JPasswordField'?this:null;} "
    "getAccessibleEditableText():any{return this.getAccessibleText();} "
    "getCharCount():number{return this.owner.text.length;} "
    "getCaretPosition():number{return this.owner.getCaretPosition();} "
    "getSelectionStart():number{return "
    "this.owner.start;}getSelectionEnd():number{return this.owner.end;} "
    "getSelectedText():any{return "
    "this.owner.start===this.owner.end?null:this.getTextRange(this.owner.start,this."
    "owner.end);} "
    "getTextRange(i:number,j:number):any{if(i<0||j<0||i>this.getCharCount()||j>this."
    "getCharCount())return null;const text=this.owner.text.substring(i,j);return "
    "this.owner.kind==='JPasswordField'?'•'.repeat(text.length):text;} "
    "getAtIndex(part:number,i:number):any{if(i<0||i>=this.getCharCount())return "
    "null;if(part!==1)throw new Error('Unsupported text boundary');return "
    "this.getTextRange(i,i+1);} "
    "getBeforeIndex(part:number,i:number):any{return "
    "i>=this.getCharCount()?null:this.getAtIndex(part,i-1);} "
    "getAfterIndex(part:number,i:number):any{return "
    "i<0?null:this.getAtIndex(part,i+1);} "
    "selectText(i:number,j:number){const "
    "c=this.owner;c.setCaretPosition(Math.max(0,Math.min(i,c.text.length)));c."
    "setSelectionEnd(Math.max(c.start,j));} "
    "setTextContents(s:string){if(this.owner.Editable)this.owner.setText(s);} "
    "replaceText(i:number,j:number,s:string){const "
    "c=this.owner;if(!c.Editable||i<0||i>j||j>c.text.length)return;c.replaceRange(s,i,"
    "j);c.setCaretPosition(i+s.length);} "
    "insertTextAtIndex(i:number,s:string){this.replaceText(i,i,s);}delete(i:number,j:"
    "number){this.replaceText(i,j,'');} "
    "} "
    "class $ButtonGroup { "
    "buttons:any[]=[];selected:any=null; "
    "getSelection():any{return this.selected;}getButtonCount(){return "
    "this.buttons.length;} "
    "getElements():any{let i=0;const a=this.buttons;return "
    "{hasMoreElements:()=>i<a.length,nextElement:()=>{if(i>=a.length)throw new "
    "Error('NoSuchElementException');return a[i++];}};} "
    "add(b:any){if(b===null)return;this.buttons.push(b);const "
    "m=b.getModel();if(m.isSelected()){if(this.selected===null)this.selected=m;else "
    "m.setSelected(false);}m.setGroup(this);} "
    "remove(b:any){if(b===null)return;const "
    "i=this.buttons.indexOf(b);if(i>=0)this.buttons.splice(i,1);const "
    "m=b.getModel();if(m===this.selected)this.selected=null;m.setGroup(null);} "
    "isSelected(m:any){return m===this.selected;} "
    "clearSelection(){const "
    "old=this.selected;this.selected=null;if(old!==null)old.applySelection(false);} "
    "setSelected(m:any,v:boolean){if(!v||m===null||this.selected===m)return;const "
    "old=this.selected;this.selected=m;if(old!==null)old.applySelection(false);m."
    "applySelection(true);} "
    "} "
#include "swing_widget_event.h"
#include "swing_spinner.h"
#include "swing_plaf.h"
#include "swing_delegates.h"
#include "swing_icons.h"
#include "swing_measure.h"
#include "swing_insets.h"
#include "swing_cellvalues.h"
#include "swing_choosers.h"
#include "swing_editors.h"
#include "swing_box_layout.h"
#include "swing_formatters.h"
    "class $Swing { "
    "getNextValue():any{return "
    "this.model.getNextValue();}getPreviousValue():any{return "
    "this.model.getPreviousValue();} "
#include "swing_frame.h"
#include "swing_ui_methods.h"
#include "swing_cellmethods.h"
#include "swing_chooser_methods.h"
#include "swing_widget_text.h"
#include "swing_editor_methods.h"
#include "swing_widget_menu.h"
#include "swing_options.h"
#include "swing_scroll.h"
    "changeListeners:any[]=[];actionListeners:any[]=[];itemListeners:any[]=[];"
    "adjustmentListeners:any[]=[];observers:any[]=[];group:any=null; "
    "listen(a:any[],v:any){if(v!==null)a.unshift(v);} "
    "unlisten(a:any[],v:any){const i=a.indexOf(v);if(i>=0)a.splice(i,1);} "
    "changed():void{const "
    "listeners=this.changeListeners.slice();if(listeners.length){const e=new "
    "$JavaEvent('ChangeEvent',null,this);for(let "
    "i=0;i<listeners.length;i++)listeners[i].stateChanged(e);}if(this.kind==='"
    "JScrollBar'){const a=this.adjustmentListeners.slice();const e=new "
    "$JavaEvent('AdjustmentEvent',null,this,601,5,this.getValue(),this."
    "getValueIsAdjusting());for(let "
    "i=0;i<a.length;i++)a[i].adjustmentValueChanged(e);}const "
    "views=this.observers.slice();for(let i=0;i<views.length;i++)views[i].changed();} "
    "fireItem(v:any,b:boolean){const "
    "a=this.itemListeners.slice();if(!a.length)return;const e=new "
    "$JavaEvent('ItemEvent',null,this,701,v,b?1:2);for(let "
    "i=0;i<a.length;i++)a[i].itemStateChanged(e);} "
    "postActionEvent(){const a=this.actionListeners.slice();if(!a.length)return;const "
    "e=new $JavaEvent('ActionEvent',null,this,1001,this.getActionCommand());for(let "
    "i=0;i<a.length;i++)a[i].actionPerformed(e);} "
    "doClick(delay:number=68){if(!this.Enabled)return;this.setArmed(true);this."
    "setPressed(true);this.setPressed(false);this.setArmed(false);} "
    "getGroup():any{return this.group;}setGroup(g:any){this.group=g;} "
    "applySelection(v:boolean){if(this.Selected===v)return;this.Selected=v;this."
    "fireItem(this,v);this.changed();} "
    "addActionListener(v:any){this.listen(this.actionListeners,v);}"
    "removeActionListener(v:any){this.unlisten(this.actionListeners,v);}"
    "getActionListeners():any[]{return this.actionListeners.slice();} "
    "addItemListener(v:any){this.listen(this.itemListeners,v);}removeItemListener(v:"
    "any){this.unlisten(this.itemListeners,v);}getItemListeners():any[]{return "
    "this.itemListeners.slice();} "
    "addChangeListener(v:any){this.listen(this.changeListeners,v);}"
    "removeChangeListener(v:any){this.unlisten(this.changeListeners,v);}"
    "getChangeListeners():any[]{return this.changeListeners.slice();} "
    "addAdjustmentListener(v:any){this.listen(this.adjustmentListeners,v);}"
    "removeAdjustmentListener(v:any){this.unlisten(this.adjustmentListeners,v);}"
    "getAdjustmentListeners():any[]{return this.adjustmentListeners.slice();} "

#include "tree_view.h"
#include "table_view.h"
#include "component_state.h"
    "cols:any=null;rowHeights=new Map<number,number>(); "
    "initTable(a:any[]){const supplied=a.length&&a[0]!==null&&typeof "
    "a[0].getRowCount==='function';this.selection=supplied&&a.length>2&&a[2]!==null?a["
    "2]:new "
    "$ListSelection();this.AutoCreateColumnsFromModel=!(supplied&&a.length>1&&a[1]!=="
    "null);this.cols=this.AutoCreateColumnsFromModel?new "
    "$TableColumns():a[1];this.bindTable(supplied?a[0]:new "
    "$TableData(a.length?a[0]:0,a.length>1?a[1]:0));} "
    "bindTable(m:any){if(m===null)throw new "
    "Error('IllegalArgumentException');if(this.model!==this){if(this.model===m)return;"
    "const "
    "v=this.model.views;v.splice(v.indexOf(this),1);}this.model=m;m.views.push(this);"
    "this.structureChanged();} "
    "structureChanged(){this.clearSelection();this.rowHeights.clear();if(this."
    "AutoCreateColumnsFromModel)this.createDefaultColumnsFromModel();} "
    "createDefaultColumnsFromModel(){while(this.cols.getColumnCount())this.cols."
    "removeColumn(this.cols.getColumn(0));for(let "
    "j=0;j<this.model.getColumnCount();j++)this.addColumn(new $TableColumn(j));} "
    "getRowCount():number{return "
    "this.tree!==null?this.tree.rows().length:this.model.getRowCount();}getColumnCount("
    "):number{return "
    "this.cols.getColumnCount();} "
    "getColumnModel():any{return this.cols;}setColumnModel(m:any){if(m===null)throw "
    "new "
    "Error('IllegalArgumentException');this.cols=m;if(this.header!==null)this.header."
    "setColumnModel(m);} "
    "addColumn(c:any){if(c.getHeaderValue()===null)c.setHeaderValue(this.model."
    "getColumnName(c.getModelIndex()));this.cols.addColumn(c);} "
    "removeColumn(c:any){this.cols.removeColumn(c);}moveColumn(i:number,j:number){this."
    "cols.moveColumn(i,j);} "
    "getColumn(id:any):any{return this.cols.getColumn(this.cols.getColumnIndex(id));} "
    "convertColumnIndexToModel(i:number):number{return "
    "i<0?i:this.cols.getColumn(i).getModelIndex();} "
    "convertColumnIndexToView(i:number):number{for(let "
    "j=0;j<this.getColumnCount();j++)if(this.convertColumnIndexToModel(j)===i)return "
    "j;return -1;} "
    "getColumnName(i:number):string{return "
    "this.model.getColumnName(this.convertColumnIndexToModel(i));} "
    "getValueAt(i:number,j:number):any{return "
    "this.model.getValueAt(i,this.convertColumnIndexToModel(j));} "
    "setValueAt(v:any,i:number,j:number){this.model.setValueAt(v,i,this."
    "convertColumnIndexToModel(j));} "
    "isCellEditable(i:number,j:number):boolean{return "
    "this.model.isCellEditable(i,this.convertColumnIndexToModel(j));} "
    "setShowGrid(v:boolean){this.ShowHorizontalLines=v;this.ShowVerticalLines=v;} "
    "getSelectedRow():number{return "
    "this.selection.getMinSelectionIndex();}getSelectedColumn():number{return "
    "this.cols.selection.getMinSelectionIndex();} "
    "getSelectedRows():number[]{return "
    "this.selection.getSelectedIndices();}getSelectedColumns():number[]{return "
    "this.cols.getSelectedColumns();} "
    "getSelectedRowCount():number{return "
    "this.selection.getSelectedItemsCount();}getSelectedColumnCount():number{return "
    "this.cols.getSelectedColumnCount();} "
    "isRowSelected(i:number):boolean{return "
    "this.tree!==null?this.selection.isRowSelected(i):this.selection.isSelectedIndex(i)"
    ";}isColumnSelected(i:number):boolean{return "
    "this.cols.selection.isSelectedIndex(i);} "
    "isCellSelected(i:number,j:number){const "
    "r=this.RowSelectionAllowed,c=this.cols.allowed;return "
    "(r||c)&&(!r||this.isRowSelected(i))&&(!c||this.isColumnSelected(j));} "
    "selectAll(){if(this.caret!==null){this.select(0,this.getText().length);return;}if("
    "this.getRowCount()&&this.getColumnCount()){this."
    "setRowSelectionInterval(0,this.getRowCount()-1);this.setColumnSelectionInterval(0,"
    "this.getColumnCount()-1);}} "
    "interval(rows:boolean,a:number,b:number):any{const "
    "n=rows?this.getRowCount():this.getColumnCount();if(a<0||b<0||a>=n||b>=n)throw new "
    "Error('IllegalArgumentException');return "
    "rows?this.selection:this.cols.selection;} "
    "rowAtPoint(p:any){let y=p.y;if(y<0)return -1;for(let "
    "i=0;i<this.getRowCount();i++){y-=this.getRowHeight(i);if(y<0)return i;}return "
    "-1;} "
    "columnAtPoint(p:any):number{return "
    "this.cols.getColumnIndexAtX(this.direction.isLeftToRight()?p.x:this.width-p.x-1);}"
    " "
    "setRowSelectionInterval(a:number,b:number){this.interval(true,a,b)."
    "setSelectionInterval(a,b);} "
    "addRowSelectionInterval(a:number,b:number){this.interval(true,a,b)."
    "addSelectionInterval(a,b);} "
    "removeRowSelectionInterval(a:number,b:number){this.interval(true,a,b)."
    "removeSelectionInterval(a,b);} "
    "setColumnSelectionInterval(a:number,b:number){this.interval(false,a,b)."
    "setSelectionInterval(a,b);} "
    "addColumnSelectionInterval(a:number,b:number){this.interval(false,a,b)."
    "addSelectionInterval(a,b);} "
    "removeColumnSelectionInterval(a:number,b:number){this.interval(false,a,b)."
    "removeSelectionInterval(a,b);} "

    "role:any=null;context:any=null;withRole(r:any):$Swing{this.role=r;return this;} "
    "getAccessibleContext():$SwingAccess{if(this.context===null)this.context=new "
    "$SwingAccess(this);return this.context;} "
    "firstPane:any=null;secondPane:any=null;weight=0; "
    "setLeftComponent(c:any){if(this.firstPane!==null)this.remove(this.firstPane);if(c!"
    "==null)this.attach(c,-1);this.firstPane=c;} "
    "setRightComponent(c:any){if(this.secondPane!==null)this.remove(this.secondPane);"
    "if(c!==null)this.attach(c,-1);this.secondPane=c;} "
    "getLeftComponent():any{return this.firstPane;}getRightComponent():any{return "
    "this.secondPane;} "
    "setTopComponent(c:any){this.setLeftComponent(c);}setBottomComponent(c:any){this."
    "setRightComponent(c);} "
    "getTopComponent():any{return this.firstPane;}getBottomComponent():any{return "
    "this.secondPane;} "
    "getResizeWeight(){return this.weight;}setResizeWeight(v:number){if(v<0||v>1)throw "
    "new Error('IllegalArgumentException');this.weight=v;} "
    "getView():any{return this.children.length?this.children[0]:null;} "
    "setView(c:any){this.viewSized=false;this.removeAll();if(c!==null)this.attach(c,-1)"
    ";} "
    "setBackingStoreEnabled(b:boolean){this.ScrollMode=b?2:1;}isBackingStoreEnabled(){"
    "return this.ScrollMode===2;} "
    "manager:any=null;direction:any=$unknownOrientation; "
    "setComponentOrientation(o:any):void{this.direction=o;}getComponentOrientation():"
    "any{return this.direction;} "
    "applyComponentOrientation(o:any):void{if(o===null)throw new "
    "Error('NullPointerException');this.direction=o;if(this.kind==='JMenu'&&this.popup!"
    "==null)this.popup.applyComponentOrientation(o);for(let "
    "i=0;i<this.children.length;i++)this.children[i].applyComponentOrientation(o);} "
    "changeShape(a:any,b:any,c:any):void{this.setMinimumSize(a);this.setPreferredSize("
    "b);this.setMaximumSize(c);if(this.parent!==null&&this.parent.manager instanceof "
    "$BoxLayout)this.parent.manager.invalidateLayout(this.parent);} "
    "setLayout(m:any):void{if(this.kind==='Box')throw new "
    "Error('AWTError');if(this.kind==='JInternalFrame')this.getContentPane()."
    "setLayout(m);else this.manager=m;}getLayout():any{return this.manager;} "
    "doLayout():void{if(this.kind==='JTable')this.fitColumns();else "
    "if(this.manager!==null)this.manager.layoutContainer(this);}layout("
    "):void{this.doLayout();} "
    "parent:any=null;children:any[]=[];tabs:any[]=[];properties=new Map<any,any>(); "
    "x=0;y=0;width=0;height=0; "
    "getX(){return this.x;}getY(){return this.y;}getWidth(){return "
    "this.width;}getHeight(){return this.height;} "
    "setLocation(a:any,b:number=0){if(typeof a==='number')this.move(a,b);else "
    "this.move(a.x,a.y);} "
    "move(x:number,y:number){this.x=x;this.y=y;} "
    "setSize(w:any,h:number=0){if(typeof "
    "w==='number'){this.width=w;this.height=h;}else{this.width=w.width;this.height=w."
    "height;}} "
    "resize(w:any,h:number=0){this.setSize(w,h);} "
    "setBounds(x:any,y:number=0,w:number=0,h:number=0){this.setLocation(x,y);if(typeof "
    "x==='number')this.setSize(w,h);else this.setSize(x);} "
    "reshape(x:number,y:number,w:number,h:number){this.setBounds(x,y,w,h);} "
    "getLocation(out:any=null):any{if(out===null)out=new "
    "$Box('Point');out.move(this.x,this.y);return out;} "
    "getSize(out:any=null):any{if(out===null)out=new "
    "$Box('Dimension');out.resize(this.width,this.height);return out;} "
    "getBounds(out:any=null):any{if(out===null)out=new "
    "$Box('Rectangle');out.reshape(this.x,this.y,this.width,this.height);return out;} "
    "location(){return this.getLocation();}size(){return "
    "this.getSize();}bounds(){return this.getBounds();} "
    "inside(x:number,y:number){return x>=0&&y>=0&&x<this.width&&y<this.height;} "
    "contains(x:any,y:number=0){return typeof "
    "x==='number'?this.inside(x,y):this.inside(x.x,x.y);} "
    "locate(x:number,y:number):any{if(!this.contains(x,y))return null;for(let "
    "i=0;i<this.children.length;i++){const "
    "c=this.children[i];if(c.Visible&&c.contains(x-c.x,y-c.y))return c;}return this;} "
    "findComponentAt(p:any,y:number=0):any{const x=typeof p==='number'?p:p.x;if(typeof "
    "p!=='number')y=p.y;if(!this.Visible)return null;const c=this.locate(x,y);return "
    "c===this||c===null?c:c.findComponentAt(x-c.x,y-c.y);} "
    "border:any=null;getBorder(){return this.border;}setBorder(b:any){const "
    "old=this.border;this.border=b;this.firePropertyChange('border',old,b);} "
    "getInsets(out:any=null):any{if(this.border!==null)return "
    "this.border.getBorderInsets(this,out);if(out===null)out=new "
    "$Insets(0,0,0,0);out.set(0,0,0,0);return out;} "
    "insets(){return new $Insets(0,0,0,0);} "
    "computeVisibleRect(r:any):void{const "
    "p=this.parent;if(p===null){r.reshape(0,0,this.width,this.height);return;}p."
    "computeVisibleRect(r);const x=r.x-this.x;const y=r.y-this.y;const "
    "l=Math.max(0,x);const "
    "t=Math.max(0,y);r.reshape(l,t,Math.max(0,Math.min(this.width,x+r.width)-l),Math."
    "max(0,Math.min(this.height,y+r.height)-t));} "
    "getVisibleRect(){const r=new $Box('Rectangle');this.computeVisibleRect(r);return "
    "r;} "
    "getViewPosition(){const c=this.getView();return c===null?new $Box('Point'):new "
    "$Box('Point',-c.x,-c.y);} "
    "setViewPosition(p:any){const c=this.getView();if(c!==null)c.move(-p.x,-p.y);} "
    "getViewRect(){return new "
    "$Box('Rectangle',this.getViewPosition(),this.getSize());} "
    "getExtentSize(){return this.getSize();}setExtentSize(d:any){this.setSize(d);} "
    "viewSized=false;setViewSize(d:any){const "
    "c=this.getView();if(c!==null){c.setSize(d);this.viewSized=true;}} "
    "getViewSize():any{const c=this.getView();return c===null?new "
    "$Box('Dimension'):this.viewSized?c.getSize():c.getPreferredSize();} "
    "toViewCoordinates(v:any){return new $Box(v.kind,v);} "
    "focusKeys=true;setFocusTraversalKeysEnabled(v:boolean){this.focusKeys=v;}"
    "getFocusTraversalKeysEnabled(){return this.focusKeys;} "
    "isFocusTraversable(){return this.isFocusable();} "
    "nextFocusTarget:any=null;setNextFocusableComponent(c:any){this.nextFocusTarget=c;}"
    "getNextFocusableComponent(){return this.nextFocusTarget;} "
    "enable(b:boolean=true){this.setEnabled(b);}disable(){this.setEnabled(false);}show("
    "b:boolean=true){this.setVisible(b);}hide(){this.setVisible(false);} "
    "hintMinimum:any=null;isMinimumSizeSet(){return "
    "this.hintMinimum!==null;}setMinimumSize(d:any){this.hintMinimum=d;} "
    "getMinimumSize():any{if(this.kind==='JScrollBar'){const "
    "d=this.getPreferredSize();if(this.Orientation===1)d.height=5;else "
    "d.width=5;return d;}if(this.hintMinimum!==null)return new "
    "$Box('Dimension',this.hintMinimum);if(this.manager!==null)return "
    "this.manager.minimumLayoutSize(this);if(this.kind!=='JPanel')return "
    "this.getSize();let w=0;let h=0;let count=0;for(let "
    "i=0;i<this.children.length;i++){const c=this.children[i];if(c.Visible){const "
    "d=c.getMinimumSize();if(count++)w+=5;w+=d.width;h=Math.max(h,d.height);}}return "
    "new $Box('Dimension',w+10,h+10);} "
    "minimumSize(){return this.getMinimumSize();} "
    "hintMaximum:any=null;isMaximumSizeSet(){return "
    "this.hintMaximum!==null;}setMaximumSize(d:any){this.hintMaximum=d;} "
    "getMaximumSize():any{if(this.kind==='JScrollBar'){const "
    "d=this.getPreferredSize();if(this.Orientation===1)d.height=32767;else "
    "d.width=32767;return d;}if(this.hintMaximum!==null)return new "
    "$Box('Dimension',this.hintMaximum);if(this.manager!==null&&(this.manager.kind==='"
    "BorderLayout'||this.manager.kind==='CardLayout'||this.manager instanceof "
    "$BoxLayout))return "
    "this.manager.maximumLayoutSize(this);return new $Box('Dimension',32767,32767);} "
    "hintPreferred:any=null;isPreferredSizeSet(){return "
    "this.hintPreferred!==null;}setPreferredSize(d:any){this.hintPreferred=d;} "
    "getPreferredSize():any{if(this.hintPreferred!==null)return new "
    "$Box('Dimension',this.hintPreferred);if(this.manager!==null)return "
    "this.manager.preferredLayoutSize(this);if(this.kind!=='JPanel')return "
    "this.getSize();let w=0;let h=0;let count=0;for(let "
    "i=0;i<this.children.length;i++){const c=this.children[i];if(c.Visible){const "
    "d=c.getPreferredSize();if(count++)w+=5;w+=d.width;h=Math.max(h,d.height);}}return "
    "new $Box('Dimension',w+10,h+10);} "
    "preferredSize(){return this.getPreferredSize();} "
    "styleForeground:any=null;isForegroundSet(){return "
    "this.styleForeground!==null;}setForeground(v:any){const "
    "old=this.styleForeground;this.styleForeground=v;this.firePropertyChange('"
    "foreground',old,v);} "
    "getForeground():any{return "
    "this.styleForeground===null&&this.parent!==null?this.parent.getForeground():this."
    "styleForeground;} "
    "styleBackground:any=null;isBackgroundSet(){return "
    "this.styleBackground!==null;}setBackground(v:any){const "
    "old=this.styleBackground;this.styleBackground=v;this.firePropertyChange('"
    "background',old,v);} "
    "getBackground():any{return "
    "this.styleBackground===null&&this.parent!==null?this.parent.getBackground():this."
    "styleBackground;} "
    "styleFont:any=null;isFontSet(){return "
    "this.styleFont!==null;}setFont(v:any){const "
    "old=this.styleFont;this.styleFont=v;this.firePropertyChange('font',old,v);} "
    "getFont():any{return "
    "this.styleFont===null&&this.parent!==null?this.parent.getFont():this.styleFont;} "
    "bean:any=null;changes():any{if(this.bean===null)this.bean=new "
    "$BeanChanges(this);return this.bean;} "
    "addPropertyChangeListener(...a:any[]){this.changes().change(true,a);}"
    "removePropertyChangeListener(...a:any[]){if(this.bean!==null)this.bean.change("
    "false,a);} "
    "getPropertyChangeListeners(...a:any[]):any[]{const b=this.changes();return "
    "a.length?b.getPropertyChangeListeners(a[0]):b.getPropertyChangeListeners();} "
    "firePropertyChange(k:any,old:any,v:any){if(this.bean!==null)this.bean."
    "firePropertyChange(k,old,v);} "
    "wheel:any[]=[];hierarchy:any[]=[]; "
    "addMouseWheelListener(f:any){if(f!==null)this.wheel.push(f);}"
    "getMouseWheelListeners(){return "
    "this.wheel.slice();}removeMouseWheelListener(f:any){this.unlisten(this.wheel,f);} "
    "addHierarchyListener(f:any){if(f!==null)this.hierarchy.push(f);}"
    "getHierarchyListeners(){return "
    "this.hierarchy.slice();}removeHierarchyListener(f:any){this.unlisten(this."
    "hierarchy,f);} "
    "dispatchEvent(e:any){const id=e.getID();if(id===507){const "
    "listeners=this.wheel.slice();for(let "
    "i=0;i<listeners.length;i++)listeners[i].mouseWheelMoved(e);}else "
    "if(id===1400){const listeners=this.hierarchy.slice();for(let "
    "i=0;i<listeners.length;i++)listeners[i].hierarchyChanged(e);}else throw new "
    "Error('Unsupported AWT event '+id);} "
    "parentChanged(p:any){if(this.hierarchy.length)this.dispatchEvent(new "
    "$JavaEvent('HierarchyEvent',null,this,1400,this,p,1));} "
    "putClientProperty(k:any,v:any){if(k===null)throw new "
    "Error('NullPointerException');const "
    "old=this.getClientProperty(k);if(v===null&&old===null)return;if(v===null)this."
    "properties.delete(k);else "
    "this.properties.set(k,v);this.firePropertyChange(String(k),old,v);} "
    "getClientProperty(k:any):any{return "
    "this.properties.has(k)?this.properties.get(k):null;} "
    "getParent():any{return this.parent;} "
    "getComponents():any[]{return this.children.slice();} "
    "getComponentCount():number{return "
    "this.children.length;}countComponents():number{return this.children.length;} "
    "getComponent(i:number=-1):any{if(i===-1&&this.kind.endsWith('MenuItem'))return "
    "this;if(i===-1&&this.kind==='JToolTip')return "
    "this.tipTarget;if(i===-1&&(this.kind==='JMenu'||this.kind==='"
    "JPopupMenu'||this.kind==='JMenuBar'))return "
    "this;if(i<0||i>=this.children.length)throw new "
    "Error('ArrayIndexOutOfBoundsException');return this.children[i];} "
    "getComponentZOrder(c:any){return this.children.indexOf(c);} "
    "isAncestorOf(c:any){for(let "
    "p:any=c===null?null:c.parent;p!==null;p=p.parent)if(p===this)return true;return "
    "false;} "
    "attach(c:any,i:number){if(c===this||c.isAncestorOf(this))throw new "
    "Error('IllegalArgumentException');if(i< -1||i>this.children.length)throw new "
    "Error('IllegalArgumentException');if(c.parent!==null)c.parent.remove(c);if(i===-1)"
    "i=this.children.length;if(i>this.children.length)throw new "
    "Error('IllegalArgumentException');this.children.splice(i,0,c);c.parent=this;c."
    "parentChanged(this);} "
    "setComponentZOrder(c:any,i:number){if(i<0||i>this.children.length||(c.parent==="
    "this&&i===this.children.length))throw new "
    "Error('IllegalArgumentException');this.attach(c,i);} "
    "add(first:any,second:any=null,index:number=-1):any{ "
    "if(this.kind==='JInternalFrame')return "
    "this.getContentPane().add(first,second,index);let child=first;let label:any=null; "
    "if(typeof first==='string'){if(second===null)child=new "
    "$Swing('JMenuItem',first);else{child=second;label=first;}} "
    "else if(typeof second==='number')index=second;else if(typeof "
    "second==='string')label=second; "
    "if(this.kind==='JTabbedPane')this.insertTab(label===null?child.Name:label,null,"
    "child,null,index===-1?this.tabs.length:index); "
    "else if(this.kind==='JMenu')this.getPopupMenu().attach(child,index); "
    "else "
    "if(this.kind==='JLayeredPane'||this.kind==='JDesktopPane'){this.attach(child,-1);"
    "this.setLayer(child,child.layer,index);}else{this.attach(child,index);if(this."
    "manager!==null)this.manager."
    "addLayoutComponent(child,label);}return child;} "
    "remove(c:any){if(this.kind==='JInternalFrame'&&c!==this.frameRoot){this."
    "getContentPane().remove(c);return;}if(this.kind==='JMenu'){this.getPopupMenu()."
    "remove(c);return;} "
    "if(this.kind==='JTabbedPane'){const at=typeof "
    "c==='number'?c:this.indexOfComponent(c);if(at>=0||typeof "
    "c==='number')this.removeTabAt(at);return;} "
    "const i=typeof c==='number'?c:this.children.indexOf(c);if(i<0&&typeof "
    "c!=='number')return;if(i<0||i>=this.children.length)throw new "
    "Error('ArrayIndexOutOfBoundsException');if(this.firstPane===this.children[i])this."
    "firstPane=null;if(this.secondPane===this.children[i])this.secondPane=null;"
    "if(this.manager!==null)this.manager.removeLayoutComponent(this.children[i]);this."
    "children[i].parent=null;const "
    "removed=this.children.splice(i,1);removed[0].parentChanged(this);} "
    "removeAll(){if(this.kind==='JMenu'){this.getPopupMenu().removeAll();return;}if("
    "this.kind==='JTabbedPane'){while(this.tabs.length)this.removeTabAt(this.tabs."
    "length-1);return;}while(this.children.length)this.remove(this.children.length-1);}"
    " "
    "getTabCount(){return this.tabs.length;} "
    "tab(i:number):any{if(i<0||i>=this.tabs.length)throw new "
    "Error('IndexOutOfBoundsException');return this.tabs[i];} "
    "insertTab(title:any,icon:any,c:any,tip:any,i:number){if(i<0||i>this.tabs.length)"
    "throw new Error('IndexOutOfBoundsException'); "
    "if(c!==null){const "
    "old=this.indexOfComponent(c);if(old>=0){this.removeTabAt(old);if(old<i)i--;}this."
    "attach(c,-1);} "
    "const "
    "selected=this.getSelectedIndex();this.tabs.splice(i,0,{title:title===null?'':"
    "title,icon:icon,child:c,tip:tip,enabled:true,mnemonic:0,display:-1,header:null}); "
    "if(this.tabs.length===1)this.setSelectedIndex(0);else "
    "if(selected>=i)this.setSelectedIndex(selected+1);this.syncTabs();} "
    "addTab(t:string,a:any,...rest:any[]){this.insertTab(t,rest.length?a:null,rest."
    "length?rest[0]:a,rest.length>1?rest[1]:null,this.tabs.length);} "
    "syncTabs(){if(this.kind==='JTabbedPane')for(let i=0;i<this.tabs.length;i++){const "
    "c=this.tabs[i].child;if(c!==null)c.setVisible(i===this.getSelectedIndex());}} "
    "removeTabAt(i:number){const c=this.tab(i).child;const "
    "selected=this.getSelectedIndex();this.tabs.splice(i,1);if(c!==null){this.children."
    "splice(this.children.indexOf(c),1);c.parent=null;c.setVisible(true);}if(selected>"
    "i||selected>=this.tabs.length)this.setSelectedIndex(selected-1);this.syncTabs();} "
    "getSelectedComponent():any{const i=this.getSelectedIndex();return "
    "i<0?null:this.tab(i).child;} "
    "setSelectedComponent(c:any){const i=this.indexOfComponent(c);if(i<0)throw new "
    "Error('IllegalArgumentException');this.setSelectedIndex(i);} "
    "indexOfComponent(c:any):number{for(let "
    "i=0;i<this.tabs.length;i++)if(this.tabs[i].child===c)return i;return -1;} "
    "indexOfTabComponent(c:any):number{if(c!==null)for(let "
    "i=0;i<this.tabs.length;i++)if(this.tabs[i].header===c)return i;return -1;} "
    "indexOfTab(t:any):number{for(let i=0;i<this.tabs.length;i++)if((typeof "
    "t==='string'?this.tabs[i].title:this.tabs[i].icon)===t)return i;return -1;} "
    "getComponentAt(i:any,y:any=null):any{if(typeof i!=='number')return "
    "this.locate(i.x,i.y);return y===null?this.tab(i).child:this.locate(i,y);} "
    "setComponentAt(i:number,c:any){const "
    "t=this.tab(i);if(t.child===c)return;if(t.child!==null){t.child.parent=null;this."
    "children.splice(this.children.indexOf(t.child),1);}if(c!==null)this.attach(c,-1);"
    "t.child=c;this.syncTabs();} "
    "getTitleAt(i:number){return "
    "this.tab(i).title;}setTitleAt(i:number,v:string){this.tab(i).title=v;this."
    "setMnemonicAt(i,this.tab(i).mnemonic);} "
    "getToolTipTextAt(i:number){return "
    "this.tab(i).tip;}setToolTipTextAt(i:number,v:string){this.tab(i).tip=v;} "
    "isEnabledAt(i:number){return "
    "this.tab(i).enabled;}setEnabledAt(i:number,v:boolean){this.tab(i).enabled=v;} "
    "getMnemonicAt(i:number){return "
    "this.tab(i).mnemonic;}setMnemonicAt(i:number,v:number){const "
    "t=this.tab(i);t.mnemonic=v;t.display=v===0||t.title===null?-1:t.title.toUpperCase("
    ").indexOf(String.fromCharCode(v).toUpperCase());} "
    "getDisplayedMnemonicIndexAt(i:number){return "
    "this.tab(i).display;}setDisplayedMnemonicIndexAt(i:number,v:number){const "
    "t=this.tab(i);if(v< -1||v>=t.title.length)throw new "
    "Error('IllegalArgumentException');t.display=v;} "
    "getTabComponentAt(i:number){return "
    "this.tab(i).header;}setTabComponentAt(i:number,v:any){const "
    "old=this.indexOfTabComponent(v);if(old>=0)this.tab(old).header=null;this.tab(i)."
    "header=v;} "
    "popup:any=null;invoker:any=null; "
    "getPopupMenu():any{if(this.popup===null){this.popup=new "
    "$Swing('JPopupMenu');this.popup.invoker=this;}return this.popup;} "
    "getInvoker():any{return this.invoker;}setInvoker(v:any){this.invoker=v;} "
    "getItemCount(){return "
    "this.kind==='JComboBox'?this.model.getSize():this.getMenuComponentCount();}"
    "getMenuComponentCount():number{return this.getPopupMenu().children.length;} "
    "getMenuComponent(i:number):any{return "
    "this.getPopupMenu().getComponent(i);}getMenuComponents():any[]{return "
    "this.getPopupMenu().getComponents();} "
    "getItem(i:number):any{const c=this.getMenuComponent(i);return "
    "c.kind==='JSeparator'?null:c;} "
    "getMenuCount(){return this.children.length;}getMenu(i:number):any{const "
    "c=this.getComponent(i);return c.kind==='JMenu'?c:null;} "
    "getComponentAtIndex(i:number):any{return "
    "i<0||i>=this.children.length?null:this.children[i];}getComponentIndex(c:any){"
    "return this.children.indexOf(c);} "
    "addSeparator(){this.add(new "
    "$Swing('JSeparator'));}insertSeparator(i:number){this.insert(new "
    "$Swing('JSeparator'),i);} "
    "isTopLevelMenu(){return this.parent!==null&&this.parent.kind==='JMenuBar';} "
    "isMenuComponent(c:any):boolean{if(c===this)return true;const "
    "items=this.getMenuComponents();for(let "
    "i=0;i<items.length;i++)if(items[i]===c||(items[i].kind==='JMenu'&&items[i]."
    "isMenuComponent(c)))return true;return false;} "
    "getSubElements():any[]{if(this.kind==='JMenu')return [this.getPopupMenu()];const "
    "a:any[]=[];for(let i=0;i<this.children.length;i++){const "
    "k=this.children[i].kind;if(k==='JMenu'||k.endsWith('MenuItem'))a.push(this."
    "children[i]);}return a;} "
    "selection:any=null;prototypeValue:any=null;maxRows=8; "
    "getSelectionModel():any{return "
    "this.selection;}setSelectionModel(m:any){if(this.tree!==null)this.tree.bind(m);"
    "else "
    "if(this.kind==='JList'){if(this.selection!==null)this.unlisten(this.selection."
    "clients,this);this.selection=m;m.clients.push(this);}else this.selection=m;} "
    "getMaximumRowCount(){return "
    "this.maxRows;}setMaximumRowCount(v:number){this.maxRows=v;} "
    "getPrototypeCellValue():any{return "
    "this.prototypeValue;}setPrototypeCellValue(v:any):void{const "
    "old=this.prototypeValue;this.prototypeValue=v;this.firePropertyChange('"
    "prototypeCellValue',old,v);}getPrototypeDisplayValue(){return "
    "this.prototypeValue;}setPrototypeDisplayValue(v:any){this.prototypeValue=v;} "
    "getItemAt(i:number):any{return "
    "this.model.getElementAt(i);}addItem(v:any){this.model.addElement(v);}insertItemAt("
    "v:any,i:number){this.model.insertElementAt(v,i);} "
    "removeItem(v:any){this.model.removeElement(v);}removeItemAt(i:number){this.model."
    "removeElementAt(i);}removeAllItems(){this.model.removeAllElements();} "
    "getSelectedItem():any{return "
    "this.model.getSelectedItem();}setSelectedItem(v:any){if(this.Editable||v===null||"
    "this.model.getIndexOf(v)>=0){const "
    "old=this.model.getSelectedItem();this.model.setSelectedItem(v);if(old!==v){if(old!"
    "==null)this.fireItem(old,false);if(v!==null)this.fireItem(v,true);}this."
    "postActionEvent();}} "
    "getSelectedObjects():any[]{const v=this.getSelectedItem();return "
    "v===null?[]:[v];} "
    "setListData(v:any){this.setModel(new $ListData('DefaultListModel',v));} "
    "setSelectionInterval(a:number,b:number){if(this.tree!==null){this."
    "setSelectionPaths(this.tree.interval(a,b));return;}this.selection."
    "setSelectionInterval(a,b);}"
    " "
    "addSelectionInterval(a:number,b:number){if(this.tree!==null){this."
    "addSelectionPaths(this.tree.interval(a,b));return;}this.selection."
    "addSelectionInterval(a,b);}"
    " "
    "removeSelectionInterval(a:number,b:number){if(this.tree!==null){this."
    "removeSelectionPaths(this.tree.interval(a,b));return;}this.selection."
    "removeSelectionInterval("
    "a,b);} "
    "getSelectedIndices():number[]{return this.selection.getSelectedIndices();} "
    "setSelectedIndices(values:number[]){this.clearSelection();for(let "
    "i=0;i<values.length;i++)if(values[i]<this.model.getSize())this."
    "addSelectionInterval(values[i],values[i]);} "
    "getMinSelectionIndex(){return "
    "this.selection.getMinSelectionIndex();}getMaxSelectionIndex(){return "
    "this.selection.getMaxSelectionIndex();} "
    "getAnchorSelectionIndex(){return "
    "this.selection.getAnchorSelectionIndex();}getLeadSelectionIndex(){return "
    "this.selection.getLeadSelectionIndex();} "
    "isSelectedIndex(i:number){return "
    "this.selection.isSelectedIndex(i);}isSelectionEmpty(){return "
    "this.selection.isSelectionEmpty();} "
    "getSelectedValue():any{const i=this.getMinSelectionIndex();return "
    "i<0||i>=this.model.getSize()?null:this.model.getElementAt(i);} "
    "getSelectedValues():any[]{const ids=this.getSelectedIndices();const "
    "vs:any[]=[];for(let "
    "i=0;i<ids.length;i++)vs.push(this.model.getElementAt(ids[i]));return vs;} "
    "setSelectedValue(v:any,scroll:boolean){for(let "
    "i=0;i<this.model.getSize();i++)if(this.model.getElementAt(i)===v){this."
    "setSelectedIndex(i);return;}this.clearSelection();} "

    "AlignmentX:any;AlignmentY:any;AutoCreateColumnsFromModel:any;AutoCreateRowSorter:"
    "any;AutoResizeMode:any;Autoscrolls:any;BlockIncrement:any;ColumnSelectionAllowed:"
    "any;Columns:any;DebugGraphicsOptions:any;Delay:any;DisplayedMnemonic:any;"
    "DisplayedMnemonicIndex:any;DividerLocation:any;DividerSize:any;EditingColumn:any;"
    "EditingRow:any;Enabled:any;ExpandsSelectedPaths:any;FillsViewportHeight:any;"
    "FixedCellHeight:any;FixedCellWidth:any;HideActionText:any;HorizontalAlignment:any;"
    "HorizontalTextPosition:any;IconTextGap:any;IgnoreRepaint:any;InheritsPopupMenu:"
    "any;Inverted:any;InvokesStopCellEditing:any;LastDividerLocation:any;"
    "LayoutOrientation:any;LineWrap:any;MajorTickSpacing:any;MinorTickSpacing:any;"
    "Mnemonic:any;Name:any;Orientation:any;PaintLabels:any;PaintTicks:any;PaintTrack:"
    "any;RowHeight:any;RowMargin:any;RowSelectionAllowed:any;Rows:any;ScrollMode:any;"
    "ScrollsOnExpand:any;Selected:any;SelectedIndex:any;SelectionMode:any;"
    "ShowHorizontalLines:any;ShowVerticalLines:any;ShowsRootHandles:any;SnapToTicks:"
    "any;SurrendersFocusOnKeystroke:any;TabLayoutPolicy:any;TabPlacement:any;TabSize:"
    "any;TipText:any;ToggleClickCount:any;ToolTipText:any;UnitIncrement:any;"
    "UpdateSelectionOnSort:any;VerifyInputWhenFocusTarget:any;VerticalAlignment:any;"
    "VerticalTextPosition:any;VisibleRowCount:any;WrapStyleWord:any;Armed:any;"
    "BorderPainted:any;BorderPaintedFlat:any;ContentAreaFilled:any;ContinuousLayout:"
    "any;DefaultCapable:any;DoubleBuffered:any;Editable:any;Floatable:any;"
    "FocusCycleRoot:any;FocusPainted:any;FocusTraversalPolicyProvider:any;Focusable:"
    "any;Indeterminate:any;LargeModel:any;LightWeightPopupEnabled:any;"
    "OneTouchExpandable:any;Opaque:any;Pressed:any;RequestFocusEnabled:any;Rollover:"
    "any;RolloverEnabled:any;RootVisible:any;StringPainted:any;Visible:any; "
    "kind:string;model:any;lo:number;hi:number;v:number;extent:number;adjust:boolean;"
    "text:any;command:any;start:number;end:number;progress:any; "
    "constructor(k:string,...a:any[]){this.kind=k;this.model=this;this.lo=0;this.hi="
    "100;this.v=0;this.extent=0;this.adjust=false;this.text='';this.command=null;this."
    "progress=null;this.start=0;this.end=0; "
    "if(k==='JToolBar.Separator')this.setSeparatorSize(a.length?a[0]:null);if(k==='"
    "JButton'||k==='JToggleButton')this.margin=new "
    "$Insets(2,14,2,14);if(k==='JCheckBox'||k==='JRadioButton')this.margin=new "
    "$Insets(2,2,2,2);if(k==='JPopupMenu'||k==='JToolBar')this.margin=new "
    "$Insets(0,0,0,0);if(k==='Panel')this.manager=a.length?a[0]:new "
    "$Layout('FlowLayout'); "
    "this.AlignmentX=0.5;this.AlignmentY=0.5;this.AutoCreateColumnsFromModel=true;this."
    "AutoCreateRowSorter=false;this.AutoResizeMode=2;this.Autoscrolls=false;this."
    "BlockIncrement=10;this.ColumnSelectionAllowed=false;this.Columns=0;this."
    "DebugGraphicsOptions=0;this.Delay=200;this.DisplayedMnemonic=0;this."
    "DisplayedMnemonicIndex=-1;this.DividerLocation=-1;this.DividerSize=10;this."
    "EditingColumn=-1;this.EditingRow=-1;this.Enabled=true;this.ExpandsSelectedPaths="
    "true;this.FillsViewportHeight=false;this.FixedCellHeight=-1;this.FixedCellWidth=-"
    "1;this.HideActionText=false;this.HorizontalAlignment=k==='JLabel'||k==='"
    "JTextField'?10:0;this.HorizontalTextPosition=11;this.IconTextGap=4;this."
    "IgnoreRepaint=false;this.InheritsPopupMenu=false;this.Inverted=false;this."
    "InvokesStopCellEditing=false;this.LastDividerLocation=0;this.LayoutOrientation=0;"
    "this.LineWrap=false;this.MajorTickSpacing=0;this.MinorTickSpacing=0;this.Mnemonic="
    "0;this.Name=null;this.Orientation=k==='JSplitPane'?1:0;this.PaintLabels=false;"
    "this.PaintTicks=false;this.PaintTrack=true;this.RowHeight=k==='JTree'?0:16;this."
    "RowMargin=1;this.RowSelectionAllowed=true;this.Rows=0;this.ScrollMode=1;this."
    "ScrollsOnExpand=true;this.Selected=false;this.SelectedIndex=-1;this.SelectionMode="
    "2;this.ShowHorizontalLines=true;this.ShowVerticalLines=true;this.ShowsRootHandles="
    "false;this.SnapToTicks=false;this.SurrendersFocusOnKeystroke=false;this."
    "TabLayoutPolicy=0;this.TabPlacement=1;this.TabSize=8;this.TipText=null;this."
    "ToggleClickCount=2;this.ToolTipText=null;this.UnitIncrement=1;this."
    "UpdateSelectionOnSort=true;this.VerifyInputWhenFocusTarget=true;this."
    "VerticalAlignment=0;this.VerticalTextPosition=0;this.VisibleRowCount=k==='JTree'?"
    "20:8;this.WrapStyleWord=false;this.Armed=false;this.BorderPainted=true;this."
    "BorderPaintedFlat=false;this.ContentAreaFilled=true;this.ContinuousLayout=false;"
    "this.DefaultCapable=true;this.DoubleBuffered=true;this.Editable=k!=='JTree';this."
    "Floatable=true;this.FocusCycleRoot=false;this.FocusPainted=true;this."
    "FocusTraversalPolicyProvider=false;this.Focusable=true;this.Indeterminate=false;"
    "this.LargeModel=false;this.LightWeightPopupEnabled=true;this.OneTouchExpandable="
    "false;this.Opaque=true;this.Pressed=false;this.RequestFocusEnabled=true;this."
    "Rollover=false;this.RolloverEnabled=true;this.RootVisible=true;this.StringPainted="
    "false;this.Visible=k!=='JPopupMenu'; "
    "if(k==='JMenuBar'||k==='JPopupMenu')this.selection=new "
    "$Swing('DefaultSingleSelectionModel');if(k==='Box')this.manager=new "
    "$BoxLayout('BoxLayout',this,a[0]);else "
    "if(k==='Box.Filler')this.changeShape(a[0],a[1],a[2]);else "
    "if(k==='JFileChooser'||k==='JColorChooser')"
    "this.initChooser(k,a);else if(k==='JSpinner'){if(a.length&&a[0]===null)"
    "throw new Error('NullPointerException');this.model=a.length?a[0]:new "
    "$SpinnerModel(false);}else if(k==='JScrollPane')this.initScroll(a);"
    "else "
    "if(k==='JOptionPane')this.initOptions(a);else "
    "if(k==='JInternalFrame'||k==='JRootPane'||k==='JDesktopPane'||k==='JLayeredPane'||"
    "k==='JInternalFrame.JDesktopIcon')this.initFrame(k,a);else "
    "if(k==='JTree'){this.tree=a[0];this.tree.init(this,a);}else "
    "if(k==='JTable'){this.initTable(a);this.setTableHeader(new "
    "$TableHeader(this.cols));this.viewportHint=new $Box('Dimension',450,400);}else "
    "if(k==='JList'||k==='JComboBox'){const "
    "combo=k==='JComboBox';this.model=a.length&&a[0]&&typeof "
    "a[0].getSize==='function'?a[0]:new "
    "$ListData(combo?'DefaultComboBoxModel':'DefaultListModel',a.length?a[0]:null);"
    "this.selection=new "
    "$ListSelection();if(!combo)this.selection.clients.push(this);if(combo){this."
    "Editable=false;this.command='comboBoxChanged';}}"
    "else if(k==='JSlider'||k==='JScrollBar'||k==='JProgressBar'){ "
    "if(a.length===1&&typeof a[0]==='object')this.model=a[0];else{ "
    "let min=0;let max=100;let value=0;let extent=0; "
    "if(k==='JScrollBar'){this.Orientation=a.length?a[0]:1;extent=10;if(a.length===5){"
    "value=a[1];extent=a[2];min=a[3];max=a[4];}} "
    "else{if(a.length===1)this.Orientation=a[0];const "
    "skip=(k==='JSlider'?a.length===4:a.length===3)?1:0;if(skip)this.Orientation=a[0];"
    "if(a.length>=2){min=a[skip];max=a[skip+1];}value=k==='JSlider'?(a.length>=3?a["
    "skip+2]:min+(((max-min)/2)|0)):min;} "
    "this.model=new $Swing('DefaultBoundedRangeModel',value,extent,min,max);}} "
    "else "
    "if(k==='DefaultBoundedRangeModel'){if(a.length){if(a[1]<0||a[2]>a[0]||a[0]+a[1]>a["
    "3])throw new "
    "Error('IllegalArgumentException');this.v=a[0];this.extent=a[1];this.lo=a[2];this."
    "hi=a[3];}} "
    "else if(k==='JEditorPane'||k==='JTextPane')this.initEditor(a);else "
    "if(k==='JFormattedTextField')this.initFormatted(a);else "
    "if(k==='JTextField'||k==='JPasswordField'||k==='JTextArea'){if(a.length>1&&a[1] "
    "instanceof $TextAction){const "
    "action=a.pop();this.initText(a);this.setAction(action);}else this.initText(a);} "
    "else "
    "if(k==='JTabbedPane'){this.model=new "
    "$Swing('DefaultSingleSelectionModel');if(a.length)this.TabPlacement=a[0];if(a."
    "length>1)this."
    "TabLayoutPolicy=a[1];} "
    "else if(k==='JSeparator'||k==='JSplitPane'||k==='JToolBar'){if(a.length&&typeof "
    "a[0]==='number')this.Orientation=a[0];if(k==='JToolBar'&&typeof "
    "a[0]==='string'){this.Name=a[0];if(a.length>1)this.Orientation=a[1];}if(k==='"
    "JSplitPane'){if(a.length>1&&typeof "
    "a[1]==='boolean')this.ContinuousLayout=a[1];if(a.length>=3){this.setLeftComponent("
    "a[a.length-2]);this.setRightComponent(a[a.length-1]);}}} "
    "else if(k==='JPanel'){if(a.length&&typeof a[0]!=='boolean')this.manager=a[0];else "
    "this.manager=new $Layout('FlowLayout');if(a.length&&typeof "
    "a[a.length-1]==='boolean')this.DoubleBuffered=a[a.length-1];} "
    "else if(k==='JPopupMenu'){this.text=a.length?a[0]:null;} "
    "else if(a.length&&a[0] instanceof "
    "$TextAction)this.setAction(a[0]);else if((a.length&&a[0]&&typeof "
    "a[0].getIconWidth==='function')||(a.length>1&&a[1]&&typeof "
    "a[1].getIconWidth==='function'))this.initIcon(a);else{if(a.length)this.text=a[0];"
    "if(k==='JLabel'&&"
    "a.length>1)this."
    "HorizontalAlignment=a[1];else "
    "if(k==='JMenuItem'&&a.length>1)this.Mnemonic=a[1];else "
    "if(k!=='JMenu'&&a.length>1)this.Selected=a[1];} "
    "if(this.model!==null&&this.model!==this&&this.model.observers)this.model."
    "observers.push(this);} "
    "getUIClassID():string{if(this.kind==='JInternalFrame.JDesktopIcon')return "
    "'DesktopIconUI';if(this.kind==='JPopupMenu.Separator')return "
    "'PopupMenuSeparatorUI';if(this.kind==='JToolBar.Separator')return "
    "'ToolBarSeparatorUI';return this.kind.substring(1)+'UI';} "
    "getModel():any{return "
    "this.model;}setModel(m:any):void{if(this.kind==='JSpinner'&&m===null)throw new "
    "Error('IllegalArgumentException');if(this.tree!==null){this.tree.model(m);return;}"
    "if(this.kind==='JTable'){this.bindTable(m);"
    "return;}if(this.model!==this&&this.model.observers)this.unlisten(this.model."
    "observers,this);this.model=m;if(m!==this&&m.observers)m.observers.push(this);if("
    "this.kind==='JList')this."
    "clearSelection();this.syncTabs();} "
    "getMinimum():number{return this.model.lo;}getMaximum():number{return "
    "this.model.hi;}getValue():any{return "
    "this.kind==='JFormattedTextField'?this.formattedValue:this.kind==='JSpinner'?this."
    "model.getValue():this.kind==='JOptionPane'?this."
    "optionValue:this.model.v;}getExtent():number{"
    "return "
    "this.model.extent;}getValueIsAdjusting():boolean{return "
    "this.kind==='JList'?this.selection.getValueIsAdjusting():this.model.adjust;} "
    "setValueIsAdjusting(b:boolean):void{if(this.kind==='JList')this.selection."
    "setValueIsAdjusting(b);else "
    "if(this.model.adjust!==b){this.model.adjust=b;this.model.changed();}} "
    "setRangeProperties(v:number,e:number,min:number,max:number,a:boolean):void{const "
    "m=this.model;if(min>max)min=max;if(v>max)max=v;if(v<min)min=v;if(e>max-v)e=max-v;"
    "if(e<0)e=0;if(m.lo===min&&m.hi===max&&m.v===v&&m.extent===e&&m.adjust===a)return;"
    "m.lo=min;m.hi=max;m.v=v;m.extent=e;m.adjust=a;m.changed();} "
    "setValues(v:number,e:number,l:number,h:number):void{this.setRangeProperties(v,e,l,"
    "h,this.model.adjust);} "
    "setValue(v:any):void{if(this.kind==='JFormattedTextField'){this.setFormatted(v);"
    "return;}if(this.kind==='JSpinner'){this.model.setValue(v);return;}if("
    "this.kind==='JOptionPane'){const "
    "old=this.optionValue;this.optionValue=v;this.firePropertyChange('value',old,v);"
    "return;}const "
    "m=this.model;this.setRangeProperties(Math.max(m.lo,Math.min(v,m.hi-m.extent)),m."
    "extent,m.lo,m.hi,m.adjust);} "
    "setExtent(e:number):void{const "
    "m=this.model;this.setRangeProperties(m.v,e,m.lo,m.hi,m.adjust);} "
    "setMinimum(l:number):void{const "
    "m=this.model;this.setRangeProperties(Math.max(l,m.v),m.extent,l,Math.max(l,m.hi),"
    "m.adjust);} "
    "setMaximum(h:any):void{if(this.kind==='JInternalFrame'){this.maximizeFrame(h);"
    "return;}const "
    "m=this.model;const "
    "lo=Math.min(h,m.lo),e=Math.min(h-lo,m.extent);this.setRangeProperties(Math.min(m."
    "v,h-e),e,lo,h,m.adjust);} "
    "getVisibleAmount():number{return "
    "this.getExtent();}setVisibleAmount(e:number):void{this.setExtent(e);} "
    "getPercentComplete():number{return "
    "(this.getValue()-this.getMinimum())/(this.getMaximum()-this.getMinimum());} "
    "setString(s:string):void{this.progress=s;}getString():string{return "
    "this.progress===null?String((this.getPercentComplete()*100+0.5)|0)+'%':this."
    "progress;} "
    "getLabel():any{return this.text;}setLabel(t:string):void{this.setText(t);} "
    "append(s:string):void{const "
    "p=this.getText().length;this.replaceRange(s,p,p);}insert(s:any,p:number):any{if("
    "this.kind==='"
    "JMenu'||this.kind==='JPopupMenu'){const c=typeof s==='string'?new "
    "$Swing('JMenuItem',s):s;const "
    "target=this.kind==='JMenu'?this.getPopupMenu():this;if(p<0)throw new "
    "Error('IllegalArgumentException');target.attach(c,Math.min(p,target.children."
    "length));return c;}this.replaceRange(s,p,p);} "
    "setActionCommand(c:any):void{this.command=c;}getActionCommand():any{return "
    "this.command===null&&this.kind!=='DefaultButtonModel'?this.text:this.command;} "
    "getState():boolean{return "
    "this.Selected;}setState(s:boolean):void{this.setSelected(s);} "
    "clearSelection():void{if(this.tree!==null){this.selection.clearSelection();return;"
    "}if(this.kind==='DefaultSingleSelectionModel'||this.kind==='"
    "JTabbedPane'){this.setSelectedIndex(-1);return;}if(this.kind==='JTable'){this."
    "selection.clearSelection();"
    "this.cols.selection.clearSelection();return;}if(this.kind==='JList')this."
    "selection.clearSelection();this."
    "SelectedIndex=-1;}isSelected():boolean{return "
    "this.kind==='JMenuBar'?this.selection.isSelected():this.kind==='"
    "DefaultSingleSelectionModel'?this.SelectedIndex!==-1:this.Selected;} "
    "setSelected(v:any):void{if(this.kind==='JMenuBar'||this.kind==='JPopupMenu'){this."
    "selection.setSelectedIndex(this.children.indexOf(v));return;}if(this.kind==='"
    "JInternalFrame'&&v&&this."
    "getTopLevelAncestor()===null)return;if(this.group!==null){this.group.setSelected("
    "this,v);"
    "return;}this.applySelection(v);} "
    "setEnabled(v:boolean):void{const "
    "old=this.Enabled;this.Enabled=v;this.firePropertyChange('enabled',old,v);if(!v){"
    "this.Armed=false;this.Pressed="
    "false;}}isEnabled():boolean{return this.Enabled;} "
    "setCellSelectionEnabled(v:boolean):void{this.RowSelectionAllowed=v;this."
    "setColumnSelectionAllowed(v);}getCellSelectionEnabled():boolean{return "
    "this.RowSelectionAllowed&&this.getColumnSelectionAllowed();} "
    "getAlignmentX():any{return "
    "this.AlignmentX;}setAlignmentX(v:any):void{this.AlignmentX=v;} "
    "getAlignmentY():any{return "
    "this.AlignmentY;}setAlignmentY(v:any):void{this.AlignmentY=v;} "
    "getAutoCreateColumnsFromModel():any{return "
    "this.AutoCreateColumnsFromModel;}setAutoCreateColumnsFromModel(v:any):void{if(v&&!"
    "this.AutoCreateColumnsFromModel)this.createDefaultColumnsFromModel();this."
    "AutoCreateColumnsFromModel=v;} "
    "getAutoCreateRowSorter():any{return "
    "this.AutoCreateRowSorter;}setAutoCreateRowSorter(v:any):void{this."
    "AutoCreateRowSorter=v;} "
    "getAutoResizeMode():any{return "
    "this.AutoResizeMode;}setAutoResizeMode(v:any):void{this.AutoResizeMode=v;} "
    "getAutoscrolls():any{return "
    "this.Autoscrolls;}setAutoscrolls(v:any):void{this.Autoscrolls=v;} "
    "getBlockIncrement():any{return "
    "this.BlockIncrement;}setBlockIncrement(v:any):void{this.BlockIncrement=v;} "
    "getColumnSelectionAllowed():any{return "
    "this.cols===null?this.ColumnSelectionAllowed:this.cols.allowed;}"
    "setColumnSelectionAllowed(v:any):void{if(this.cols!==null)this.cols.allowed=v;"
    "this."
    "ColumnSelectionAllowed=v;} "
    "getColumns():any{return this.Columns;}setColumns(v:any):void{if(v<0)throw new "
    "Error('IllegalArgumentException');this.Columns=v;} "
    "getDebugGraphicsOptions():any{return "
    "this.DebugGraphicsOptions;}setDebugGraphicsOptions(v:any):void{this."
    "DebugGraphicsOptions=v;} "
    "getDelay():any{return this.Delay;}setDelay(v:any):void{if(v<0)throw new "
    "Error('IllegalArgumentException');this.Delay=v;} "
    "getDisplayedMnemonic():any{return "
    "this.DisplayedMnemonic;}setDisplayedMnemonic(v:any):void{this.DisplayedMnemonic=v;"
    "} "
    "getDisplayedMnemonicIndex():any{return "
    "this.DisplayedMnemonicIndex;}setDisplayedMnemonicIndex(v:any):void{this."
    "DisplayedMnemonicIndex=v;} "
    "getDividerLocation():any{return "
    "this.DividerLocation;}setDividerLocation(v:any):void{this.DividerLocation=v;} "
    "getDividerSize():any{return "
    "this.DividerSize;}setDividerSize(v:any):void{this.DividerSize=v;} "
    "getEditingColumn():any{return "
    "this.EditingColumn;}setEditingColumn(v:any):void{this.EditingColumn=v;} "
    "getEditingRow():any{return "
    "this.EditingRow;}setEditingRow(v:any):void{this.EditingRow=v;} "
    "getExpandsSelectedPaths():any{return "
    "this.ExpandsSelectedPaths;}setExpandsSelectedPaths(v:any):void{this."
    "ExpandsSelectedPaths=v;} "
    "getFillsViewportHeight():any{return "
    "this.FillsViewportHeight;}setFillsViewportHeight(v:any):void{this."
    "FillsViewportHeight=v;} "
    "getFixedCellHeight():any{return "
    "this.FixedCellHeight;}setFixedCellHeight(v:any):void{this.FixedCellHeight=v;} "
    "getFixedCellWidth():any{return "
    "this.FixedCellWidth;}setFixedCellWidth(v:any):void{this.FixedCellWidth=v;} "
    "getHideActionText():any{return "
    "this.HideActionText;}setHideActionText(v:any):void{this.HideActionText=v;if(this."
    "boundAction!==null)this.applyAction('Name');} "
    "getHorizontalAlignment():any{return "
    "this.HorizontalAlignment;}setHorizontalAlignment(v:any):void{this."
    "HorizontalAlignment=v;} "
    "getHorizontalTextPosition():any{return "
    "this.HorizontalTextPosition;}setHorizontalTextPosition(v:any):void{this."
    "HorizontalTextPosition=v;} "
    "getIconTextGap():any{return "
    "this.IconTextGap;}setIconTextGap(v:any):void{this.IconTextGap=v;} "
    "getIgnoreRepaint():any{return "
    "this.IgnoreRepaint;}setIgnoreRepaint(v:any):void{this.IgnoreRepaint=v;} "
    "getInheritsPopupMenu():any{return "
    "this.InheritsPopupMenu;}setInheritsPopupMenu(v:any):void{this.InheritsPopupMenu=v;"
    "} "
    "getInverted():any{return this.Inverted;}setInverted(v:any):void{this.Inverted=v;} "
    "getInvokesStopCellEditing():any{return "
    "this.InvokesStopCellEditing;}setInvokesStopCellEditing(v:any):void{this."
    "InvokesStopCellEditing=v;} "
    "getLastDividerLocation():any{return "
    "this.LastDividerLocation;}setLastDividerLocation(v:any):void{this."
    "LastDividerLocation=v;} "
    "getLayoutOrientation():any{return "
    "this.LayoutOrientation;}setLayoutOrientation(v:any):void{this.LayoutOrientation=v;"
    "} "
    "getLineWrap():any{return this.LineWrap;}setLineWrap(v:any):void{this.LineWrap=v;} "
    "getMajorTickSpacing():any{return "
    "this.MajorTickSpacing;}setMajorTickSpacing(v:any):void{this.MajorTickSpacing=v;} "
    "getMinorTickSpacing():any{return "
    "this.MinorTickSpacing;}setMinorTickSpacing(v:any):void{this.MinorTickSpacing=v;} "
    "getMnemonic():any{return this.Mnemonic;}setMnemonic(v:any):void{this.Mnemonic=v;} "
    "getName():any{return this.Name;}setName(v:any):void{const "
    "old=this.Name;this.Name=v;this.firePropertyChange('name',old,v);} "
    "getOrientation():any{return "
    "this.Orientation;}setOrientation(v:any):void{if(v!==0&&v!==1)throw new "
    "Error('IllegalArgumentException');this.Orientation=v;} "
    "getPaintLabels():any{return "
    "this.PaintLabels;}setPaintLabels(v:any):void{this.PaintLabels=v;} "
    "getPaintTicks():any{return "
    "this.PaintTicks;}setPaintTicks(v:any):void{this.PaintTicks=v;} "
    "getPaintTrack():any{return "
    "this.PaintTrack;}setPaintTrack(v:any):void{this.PaintTrack=v;} "
    "getRowHeight(i:number=-1):any{return "
    "this.rowHeights.has(i)?this.rowHeights.get(i):"
    "this.RowHeight;}setRowHeight(v:number,h:any=null):void{if(this.kind==='JTable'&&("
    "h===null?v:h)<1)throw new "
    "Error('IllegalArgumentException');if(h===null){this.rowHeights.clear();this."
    "RowHeight=v;}else this.rowHeights.set(v,h);} "
    "getRowMargin():any{return "
    "this.RowMargin;}setRowMargin(v:any):void{this.RowMargin=v;} "
    "getRowSelectionAllowed():any{return "
    "this.RowSelectionAllowed;}setRowSelectionAllowed(v:any):void{this."
    "RowSelectionAllowed=v;} "
    "getRows():any{return this.Rows;}setRows(v:any):void{if(v<0)throw new "
    "Error('IllegalArgumentException');this.Rows=v;} "
    "getScrollMode():any{return "
    "this.ScrollMode;}setScrollMode(v:any):void{this.ScrollMode=v;} "
    "getScrollsOnExpand():any{return "
    "this.ScrollsOnExpand;}setScrollsOnExpand(v:any):void{this.ScrollsOnExpand=v;} "
    "getSelectedIndex():any{return "
    "this.kind==='JList'?this.getMinSelectionIndex():this.kind==='JComboBox'?this."
    "model.getIndexOf(this.model.getSelectedItem()):this.kind==='JTabbedPane'?this."
    "model.getSelectedIndex():this.SelectedIndex;}setSelectedIndex(v:any):void{if(this."
    "kind==='JList'){if(v<this.model.getSize())this.setSelectionInterval(v,v);}else "
    "if(this.kind==='JComboBox'){if(v< -1||v>=this.model.getSize())throw new "
    "Error('IllegalArgumentException');this.setSelectedItem(v===-1?null:this.getItemAt("
    "v));}else if(this.kind==='JTabbedPane'){if(v< -1||v>=this.tabs.length)throw new "
    "Error('IndexOutOfBoundsException');this.model.setSelectedIndex(v);this.syncTabs();"
    "}else if(this.SelectedIndex!==v){this.SelectedIndex=v;this.changed();}} "
    "getSelectionMode():any{return "
    "this.SelectionMode;}setSelectionMode(v:any):void{if(this.kind==='JTable'){this."
    "clearSelection();this.selection.setSelectionMode(v);this.cols.selection."
    "setSelectionMode(v);}if(this.kind==='JList')this."
    "selection.setSelectionMode(v);this.SelectionMode=v;} "
    "getShowHorizontalLines():any{return "
    "this.ShowHorizontalLines;}setShowHorizontalLines(v:any):void{this."
    "ShowHorizontalLines=v;} "
    "getShowVerticalLines():any{return "
    "this.ShowVerticalLines;}setShowVerticalLines(v:any):void{this.ShowVerticalLines=v;"
    "} "
    "getShowsRootHandles():any{return "
    "this.ShowsRootHandles;}setShowsRootHandles(v:any):void{this.ShowsRootHandles=v;} "
    "getSnapToTicks():any{return "
    "this.SnapToTicks;}setSnapToTicks(v:any):void{this.SnapToTicks=v;} "
    "getSurrendersFocusOnKeystroke():any{return "
    "this.SurrendersFocusOnKeystroke;}setSurrendersFocusOnKeystroke(v:any):void{this."
    "SurrendersFocusOnKeystroke=v;} "
    "getTabLayoutPolicy():any{return "
    "this.TabLayoutPolicy;}setTabLayoutPolicy(v:any):void{this.TabLayoutPolicy=v;} "
    "getTabPlacement():any{return "
    "this.TabPlacement;}setTabPlacement(v:any):void{this.TabPlacement=v;} "
    "getTabSize():any{return this.TabSize;}setTabSize(v:any):void{if(v<0)throw new "
    "Error('IllegalArgumentException');this.TabSize=v;} "
    "getTipText():any{return this.TipText;}setTipText(v:any):void{this.TipText=v;} "
    "getToggleClickCount():any{return "
    "this.ToggleClickCount;}setToggleClickCount(v:any):void{this.ToggleClickCount=v;} "
    "getToolTipText(e:any=null):any{return "
    "this.ToolTipText;}setToolTipText(v:any):void{const "
    "old=this.ToolTipText;this.ToolTipText=v;this.firePropertyChange('ToolTipText',old,"
    "v);} "
    "getUnitIncrement():any{return "
    "this.UnitIncrement;}setUnitIncrement(v:any):void{this.UnitIncrement=v;} "
    "getUpdateSelectionOnSort():any{return "
    "this.UpdateSelectionOnSort;}setUpdateSelectionOnSort(v:any):void{this."
    "UpdateSelectionOnSort=v;} "
    "getVerifyInputWhenFocusTarget():any{return "
    "this.VerifyInputWhenFocusTarget;}setVerifyInputWhenFocusTarget(v:any):void{this."
    "VerifyInputWhenFocusTarget=v;} "
    "getVerticalAlignment():any{return "
    "this.VerticalAlignment;}setVerticalAlignment(v:any):void{this.VerticalAlignment=v;"
    "} "
    "getVerticalTextPosition():any{return "
    "this.VerticalTextPosition;}setVerticalTextPosition(v:any):void{this."
    "VerticalTextPosition=v;} "
    "getVisibleRowCount():any{return "
    "this.VisibleRowCount;}setVisibleRowCount(v:any):void{this.VisibleRowCount=v;} "
    "getWrapStyleWord():any{return "
    "this.WrapStyleWord;}setWrapStyleWord(v:any):void{this.WrapStyleWord=v;} "
    "isArmed():any{return "
    "this.Armed;}setArmed(v:any):void{if(!this.Enabled||this.Armed===v)return;this."
    "Armed=v;this.changed();} "
    "isBorderPainted():any{return "
    "this.BorderPainted;}setBorderPainted(v:any):void{this.BorderPainted=v;} "
    "isBorderPaintedFlat():any{return "
    "this.BorderPaintedFlat;}setBorderPaintedFlat(v:any):void{this.BorderPaintedFlat=v;"
    "} "
    "isContentAreaFilled():any{return "
    "this.ContentAreaFilled;}setContentAreaFilled(v:any):void{this.ContentAreaFilled=v;"
    "} "
    "isContinuousLayout():any{return "
    "this.ContinuousLayout;}setContinuousLayout(v:any):void{this.ContinuousLayout=v;} "
    "isDefaultCapable():any{return "
    "this.DefaultCapable;}setDefaultCapable(v:any):void{this.DefaultCapable=v;} "
    "isDoubleBuffered():any{return "
    "this.DoubleBuffered;}setDoubleBuffered(v:any):void{this.DoubleBuffered=v;} "
    "isEditable():any{return this.Editable;}setEditable(v:any):void{this.Editable=v;} "
    "isFloatable():any{return "
    "this.Floatable;}setFloatable(v:any):void{this.Floatable=v;} "
    "isFocusCycleRoot(...a:any[]):any{if(a.length)return "
    "(this.FocusCycleRoot&&a[0]===this)||this.getFocusCycleRootAncestor()===a[0];"
    "return "
    "this.FocusCycleRoot;}setFocusCycleRoot(v:any):void{if(this.kind!=='JInternalFrame'"
    ")this.FocusCycleRoot=v;} "
    "isFocusPainted():any{return "
    "this.FocusPainted;}setFocusPainted(v:any):void{this.FocusPainted=v;} "
    "isFocusTraversalPolicyProvider():any{return "
    "this.FocusTraversalPolicyProvider;}setFocusTraversalPolicyProvider(v:any):void{"
    "this.FocusTraversalPolicyProvider=v;} "
    "isFocusable():any{return "
    "this.Focusable;}setFocusable(v:any):void{this.Focusable=v;} "
    "isIndeterminate():any{return "
    "this.Indeterminate;}setIndeterminate(v:any):void{this.Indeterminate=v;} "
    "isLargeModel():any{return "
    "this.LargeModel;}setLargeModel(v:any):void{this.LargeModel=v;} "
    "isLightWeightPopupEnabled():any{return "
    "this.LightWeightPopupEnabled;}setLightWeightPopupEnabled(v:any):void{this."
    "LightWeightPopupEnabled=v;} "
    "isOneTouchExpandable():any{return "
    "this.OneTouchExpandable;}setOneTouchExpandable(v:any):void{this."
    "OneTouchExpandable=v;} "
    "isOpaque():any{return this.Opaque;}setOpaque(v:any):void{this.Opaque=v;} "
    "isPressed():any{return "
    "this.Pressed;}setPressed(v:any):void{if(!this.Enabled||this.Pressed===v)return;"
    "const "
    "click=!v&&this.Armed;if(click&&['JRadioButton','JCheckBox','JToggleButton','"
    "JCheckBoxMenuItem','JRadioButtonMenuItem'].indexOf(this.kind)>=0)this.setSelected("
    "!this.Selected);this.Pressed=v;if(click)this.postActionEvent();this.changed();} "
    "isRequestFocusEnabled():any{return "
    "this.RequestFocusEnabled;}setRequestFocusEnabled(v:any):void{this."
    "RequestFocusEnabled=v;} "
    "isRollover():any{return "
    "this.Rollover;}setRollover(v:any):void{if(!this.Enabled)return;this.Rollover=v;} "
    "isRolloverEnabled():any{return "
    "this.RolloverEnabled;}setRolloverEnabled(v:any):void{this.RolloverEnabled=v;} "
    "isRootVisible():any{return "
    "this.RootVisible;}setRootVisible(v:any):void{this.RootVisible=v;} "
    "isStringPainted():any{return "
    "this.StringPainted;}setStringPainted(v:any):void{this.StringPainted=v;} "
    "isVisible(...a:any[]):any{if(a.length){const p=a[0];return "
    "p!==null&&(p.getParentPath()===null||this.isExpanded(p.getParentPath()));}return "
    "this.Visible;}setVisible(v:any):void{this.Visible=v;}} ";
