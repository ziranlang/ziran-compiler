/* Headless Swing state. Component properties use ordinary JavaBean accessors.
 * Shared models keep a separate identity and enforce range invariants. */
static int swing_type(const char *owner) {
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
  static const char *classes[] = {"JButton",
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

static const char *swing_constructor(Java *j) {
  if (!token_is(&j->l, "new")) {
    return NULL;
  }
  Lexer look = j->l;
  lex_next(&look);
  if (look.token.kind != TOK_NAME) {
    return NULL;
  }
  const char *owner = look.token.text;
  Name *import = lookup(j->declared_types, owner);
  if (import) {
    if (!import->type) {
      return NULL;
    }
    owner = import->type;
  } else if (strcmp(owner, "javax")) {
    return NULL;
  }
  lex_next(&look);
  while (token_take(&look, ".") && look.token.kind == TOK_NAME) {
    owner = format(j, "%s.%s", owner, look.token.text);
    lex_next(&look);
  }
  if (!token_is(&look, "(") || swing_type(owner) != 2) {
    return NULL;
  }
  while (j->l.token.start < look.token.start) {
    next(j);
  }
  j->swing = 1;
  write_word(j, "new $Swing");
  argument_list(j, format(j, "'%s'", owner + 12));
  return owner;
}

static const char swing_support[] =
    "class $Swing { "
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
    "if(k==='JSlider'||k==='JScrollBar'||k==='JProgressBar'){ "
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
    "else if(k==='JTextField'||k==='JPasswordField'||k==='JTextArea'){const "
    "offset=typeof "
    "a[0]==='string'?1:0;if(offset)this.text=a[0];if(k==='JTextArea'&&a.length>offset)"
    "this.Rows=a[offset];if(a.length>offset)this.Columns=a[a.length-1];} "
    "else "
    "if(k==='JTabbedPane'){if(a.length)this.TabPlacement=a[0];if(a.length>1)this."
    "TabLayoutPolicy=a[1];} "
    "else if(k==='JSeparator'||k==='JSplitPane'||k==='JToolBar'){if(a.length&&typeof "
    "a[0]==='number')this.Orientation=a[0];if(k==='JToolBar'&&typeof "
    "a[0]==='string'){this.Name=a[0];if(a.length>1)this.Orientation=a[1];}if(k==='"
    "JSplitPane'&&a.length>1)this.ContinuousLayout=a[1];} "
    "else if(k==='JPanel'){if(a.length)this.DoubleBuffered=a[0];} "
    "else if(k==='JPopupMenu'){this.text=a.length?a[0]:null;} "
    "else{if(a.length)this.text=a[0];if(k==='JLabel'&&a.length>1)this."
    "HorizontalAlignment=a[1];else "
    "if(k==='JMenuItem'&&a.length>1)this.Mnemonic=a[1];else "
    "if(k!=='JMenu'&&a.length>1)this.Selected=a[1];} "
    "} "
    "getUIClassID():string{return this.kind.substring(1)+'UI';} "
    "getModel():any{return this.model;}setModel(m:any):void{this.model=m;} "
    "getMinimum():number{return this.model.lo;}getMaximum():number{return "
    "this.model.hi;}getValue():number{return this.model.v;}getExtent():number{return "
    "this.model.extent;}getValueIsAdjusting():boolean{return this.model.adjust;} "
    "setValueIsAdjusting(b:boolean):void{this.model.adjust=b;} "
    "setRangeProperties(v:number,e:number,min:number,max:number,a:boolean):void{const "
    "m=this.model;if(min>max)min=max;if(v>max)max=v;if(v<min)min=v;if(e>max-v)e=max-v;"
    "if(e<0)e=0;m.lo=min;m.hi=max;m.v=v;m.extent=e;m.adjust=a;} "
    "setValues(v:number,e:number,l:number,h:number):void{this.setRangeProperties(v,e,l,"
    "h,this.model.adjust);} "
    "setValue(v:number):void{const "
    "m=this.model;m.v=v<m.lo?m.lo:v>m.hi-m.extent?m.hi-m.extent:v;} "
    "setExtent(e:number):void{const "
    "m=this.model;m.extent=e<0?0:e>m.hi-m.v?m.hi-m.v:e;} "
    "setMinimum(l:number):void{const "
    "m=this.model;m.lo=l;if(m.hi<l)m.hi=l;if(m.v<l)m.v=l;this.setExtent(m.extent);} "
    "setMaximum(h:number):void{const "
    "m=this.model;m.hi=h;if(m.lo>h)m.lo=h;if(m.extent>h-m.lo)m.extent=h-m.lo;this."
    "setValue(m.v);} "
    "getVisibleAmount():number{return "
    "this.getExtent();}setVisibleAmount(e:number):void{this.setExtent(e);} "
    "getPercentComplete():number{return "
    "(this.getValue()-this.getMinimum())/(this.getMaximum()-this.getMinimum());} "
    "setString(s:string):void{this.progress=s;}getString():string{return "
    "this.progress===null?String((this.getPercentComplete()*100+0.5)|0)+'%':this."
    "progress;} "
    "getText():any{return "
    "this.text;}setText(t:string):void{this.text=t;this.start=0;this.end=0;} "
    "getLabel():any{return this.text;}setLabel(t:string):void{this.setText(t);} "
    "append(s:string):void{this.text+=s;}insert(s:string,p:number):void{this."
    "replaceRange(s,p,p);} "
    "replaceRange(s:string,p:number,q:number):void{if(p<0||p>q||q>this.text.length)"
    "throw new "
    "Error('IllegalArgumentException');this.text=this.text.substring(0,p)+s+this.text."
    "substring(q);} "
    "getSelectionStart():number{return this.start;}getSelectionEnd():number{return "
    "this.end;}getCaretPosition():number{return this.end;} "
    "setCaretPosition(v:number):void{if(v<0||v>this.text.length)throw new "
    "Error('IllegalArgumentException');this.start=v;this.end=v;} "
    "setSelectionStart(v:number):void{this.start=v<0?0:v>this.text.length?this.text."
    "length:v;if(this.start>this.end)this.end=this.start;} "
    "setSelectionEnd(v:number):void{this.end=v<this.start?this.start:v>this.text."
    "length?this.text.length:v;} "
    "setActionCommand(c:string):void{this.command=c;}getActionCommand():any{return "
    "this.command===null&&this.kind!=='DefaultButtonModel'?this.text:this.command;} "
    "getState():boolean{return "
    "this.Selected;}setState(s:boolean):void{this.Selected=s;} "
    "clearSelection():void{this.SelectedIndex=-1;}isSelected():boolean{return "
    "this.kind==='DefaultSingleSelectionModel'?this.SelectedIndex!==-1:this.Selected;} "
    "setSelected(v:boolean):void{this.Selected=v;} "
    "setEnabled(v:boolean):void{this.Enabled=v;if(!v){this.Armed=false;this.Pressed="
    "false;}}isEnabled():boolean{return this.Enabled;} "
    "setCellSelectionEnabled(v:boolean):void{this.RowSelectionAllowed=v;this."
    "ColumnSelectionAllowed=v;}getCellSelectionEnabled():boolean{return "
    "this.RowSelectionAllowed&&this.ColumnSelectionAllowed;} "
    "getAlignmentX():any{return "
    "this.AlignmentX;}setAlignmentX(v:any):void{this.AlignmentX=v;} "
    "getAlignmentY():any{return "
    "this.AlignmentY;}setAlignmentY(v:any):void{this.AlignmentY=v;} "
    "getAutoCreateColumnsFromModel():any{return "
    "this.AutoCreateColumnsFromModel;}setAutoCreateColumnsFromModel(v:any):void{this."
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
    "this.ColumnSelectionAllowed;}setColumnSelectionAllowed(v:any):void{this."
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
    "this.HideActionText;}setHideActionText(v:any):void{this.HideActionText=v;} "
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
    "getName():any{return this.Name;}setName(v:any):void{this.Name=v;} "
    "getOrientation():any{return "
    "this.Orientation;}setOrientation(v:any):void{if(v!==0&&v!==1)throw new "
    "Error('IllegalArgumentException');this.Orientation=v;} "
    "getPaintLabels():any{return "
    "this.PaintLabels;}setPaintLabels(v:any):void{this.PaintLabels=v;} "
    "getPaintTicks():any{return "
    "this.PaintTicks;}setPaintTicks(v:any):void{this.PaintTicks=v;} "
    "getPaintTrack():any{return "
    "this.PaintTrack;}setPaintTrack(v:any):void{this.PaintTrack=v;} "
    "getRowHeight():any{return "
    "this.RowHeight;}setRowHeight(v:any):void{this.RowHeight=v;} "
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
    "this.SelectedIndex;}setSelectedIndex(v:any):void{this.SelectedIndex=v;} "
    "getSelectionMode():any{return "
    "this.SelectionMode;}setSelectionMode(v:any):void{this.SelectionMode=v;} "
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
    "getToolTipText():any{return "
    "this.ToolTipText;}setToolTipText(v:any):void{this.ToolTipText=v;} "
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
    "this.Armed;}setArmed(v:any):void{if(!this.Enabled)return;this.Armed=v;} "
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
    "isFocusCycleRoot():any{return "
    "this.FocusCycleRoot;}setFocusCycleRoot(v:any):void{this.FocusCycleRoot=v;} "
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
    "this.Pressed;}setPressed(v:any):void{if(!this.Enabled)return;this.Pressed=v;} "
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
    "isVisible():any{return this.Visible;}setVisible(v:any):void{this.Visible=v;}} ";
