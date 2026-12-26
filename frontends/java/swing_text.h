/* Plain text, attributed values and cursor state for Swing text operations. */
static const char *swing_text_type(const char *owner) {
  if (strncmp(owner, "javax.swing.text.", 17)) {
    return NULL;
  }
  const char *s = owner + 17;
  if (!strcmp(s, "ElementIterator")) {
    return "$ElementIterator";
  }
  if (!strcmp(s, "StyleContext") || !strcmp(s, "AbstractDocument.AttributeContext")) {
    return "$StyleContext";
  }
  if (!strcmp(s, "StyleContext.NamedStyle")) {
    return "$Style";
  }
  if (!strcmp(s, "StyleContext.SmallAttributeSet")) {
    return "$CompactAttrs";
  }
  if (!strcmp(s, "EditorKit") || !strcmp(s, "DefaultEditorKit") ||
      !strcmp(s, "StyledEditorKit")) {
    return "$EditorKit";
  }
  if (!strcmp(s, "DefaultStyledDocument") || !strcmp(s, "StyledDocument")) {
    return "$StyledDoc";
  }
  if (!strcmp(s, "Style")) {
    return "$Style";
  }
  if (!strcmp(s, "PlainDocument") || !strcmp(s, "Document") ||
      !strcmp(s, "AbstractDocument")) {
    return "$PlainDoc";
  }
  if (!strcmp(s, "SimpleAttributeSet") || !strcmp(s, "MutableAttributeSet") ||
      !strcmp(s, "AttributeSet")) {
    return "$Attrs";
  }
  if (!strcmp(s, "GapContent") || !strcmp(s, "StringContent") ||
      !strcmp(s, "AbstractDocument.Content")) {
    return "$TextContent";
  }
  if (!strcmp(s, "Element")) {
    return "$TextElement";
  }
  if (!strcmp(s, "Position")) {
    return "$TextPosition";
  }
  if (!strcmp(s, "Segment")) {
    return "$Segment";
  }
  if (!strcmp(s, "TabStop")) {
    return "$Tab";
  }
  if (!strcmp(s, "TabSet")) {
    return "$Tabs";
  }
  return NULL;
}

static void enable_styles(Java *j) {
  j->styled = j->swing_text = j->awt = j->geometry = 1;
  j->numeric |= 1;
}

static const char *style_call(Java *j) {
  Lexer look;
  const char *context = sdk_call(j, "javax.swing.text.StyleContext", &look);
  if (context && !strcmp(context, "getDefaultStyleContext")) {
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    enable_styles(j);
    write_word(j, "$defaultContext");
    arguments(j);
    return "javax.swing.text.StyleContext";
  }
  const char *name = sdk_member(j, "javax.swing.text.StyleConstants", &look);
  if (!name) {
    return NULL;
  }
  if (!strcmp(name, "NameAttribute")) {
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    enable_styles(j);
    write_word(j, "$nameAttribute");
    return "Object";
  }
  const int call = token_is(&look, "(");
  const int set = call && !strncmp(name, "set", 3);
  const int predicate = call && !strncmp(name, "is", 2);
  if (call && !set && !predicate && strncmp(name, "get", 3)) {
    return NULL;
  }
  const char *key = call ? name + (predicate ? 2 : 3) : name;
  if (!strcmp(key, "Family")) {
    key = "FontFamily";
  }
  if (!strcmp(key, "Size")) {
    key = "FontSize";
  }

  static const struct {
    const char *key, *type, *initial;
  } props[] = {{"FontFamily", "String", "'Monospaced'"},
               {"FontSize", "int", "12"},
               {"Bold", "boolean", "false"},
               {"Italic", "boolean", "false"},
               {"Underline", "boolean", "false"},
               {"StrikeThrough", "boolean", "false"},
               {"Superscript", "boolean", "false"},
               {"Subscript", "boolean", "false"},
               {"Alignment", "int", "0"},
               {"BidiLevel", "int", "0"},
               {"FirstLineIndent", "float", "0"},
               {"LeftIndent", "float", "0"},
               {"RightIndent", "float", "0"},
               {"LineSpacing", "float", "0"},
               {"SpaceAbove", "float", "0"},
               {"SpaceBelow", "float", "0"},
               {"Foreground", "java.awt.Color", "new $AColor(0)"},
               {"Background", "java.awt.Color", "new $AColor(0)"},
               {"TabSet", "javax.swing.text.TabSet", "null"}};

  for (size_t i = 0; i < sizeof(props) / sizeof(props[0]); i++) {
    if (strcmp(key, props[i].key)) {
      continue;
    }
    if (call && !set && predicate != (!strcmp(props[i].type, "boolean"))) {
      return NULL;
    }
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    enable_styles(j);
    const char *id = format(j, "$styleKeys[%zu]", i);
    if (!call) {
      write_word(j, id);
      return "Object";
    }
    write_word(j, set ? "$styleSet" : "$styleGet");
    argument_list(j, set ? id : format(j, "%s,%s", id, props[i].initial));
    return set ? "void" : props[i].type;
  }
  return NULL;
}

static const char *swing_text_constructor(Java *j, const char *owner, Lexer look) {
  const char *type = swing_text_type(owner);
  if (type && token_take(&look, "[") && token_take(&look, "]") &&
      token_is(&look, "{")) {
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    j->swing_text = 1;
    array_initializer(j, owner);
    return format(j, "%s[]", owner);
  }
  if (!type || !token_is(&look, "(")) {
    return NULL;
  }
  while (j->l.token.start < look.token.start) {
    next(j);
  }
  j->swing_text = 1;
  if (!strcmp(type, "$EditorKit")) {
    enable_styles(j);
    write_word(j, "new $EditorKit");
    argument_list(j, !strcmp(owner, "javax.swing.text.StyledEditorKit") ? "true"
                                                                        : "false");
    return owner;
  }
  if (!strcmp(type, "$StyledDoc") || !strcmp(type, "$StyleContext")) {
    enable_styles(j);
  }
  write_word(j, format(j, "new %s", type));
  arguments(j);
  return owner;
}

static const char swing_text_support[] =
    "class "
    "$AttrNames{keys:any[];i:number=0;constructor(a:any[]){this.keys=a.slice();}"
    "hasMoreElements():boolean{return "
    "this.i<this.keys.length;}nextElement():any{if(!this.hasMoreElements())throw new "
    "Error('NoSuchElementException');return this.keys[this.i++];}} "
    "class $Attrs{ "
    "keys:any[]=[];values:any[]=[];parent:any=null; "
    "constructor(a?:any){if(a!==undefined)this.addAttributes(a);} "
    "getAttributeCount():number{return "
    "this.keys.length+(this.parent===null?0:1);}isEmpty():boolean{return "
    "this.getAttributeCount()===0;} "
    "getAttributeNames():$AttrNames{return new "
    "$AttrNames(this.keys);}isDefined(k:any):boolean{return this.keys.indexOf(k)>=0;} "
    "getAttribute(k:any):any{const i=this.keys.indexOf(k);return "
    "i>=0?this.values[i]:this.parent===null?null:this.parent.getAttribute(k);} "
    "addAttribute(k:any,v:any):void{const "
    "i=this.keys.indexOf(k);if(i<0){this.keys.push(k);this.values.push(v);}else "
    "this.values[i]=v;} "
    "addAttributes(a:$Attrs):void{for(let "
    "i=0;i<a.keys.length;i++)this.addAttribute(a.keys[i],a.values[i]);if(a.parent!=="
    "null)this.parent=a.parent;} "
    "removeAttribute(k:any):void{const "
    "i=this.keys.indexOf(k);if(i>=0){this.keys.splice(i,1);this.values.splice(i,1);}} "
    "removeAttributes(a:any):void{if(a instanceof "
    "$AttrNames){while(a.hasMoreElements())this.removeAttribute(a.nextElement());}else{"
    "for(let "
    "i=a.keys.length-1;i>=0;i--)if(this.containsAttribute(a.keys[i],a.values[i]))this."
    "removeAttribute(a.keys[i]);if(a.parent===this.parent)this.parent=null;}} "
    "containsAttribute(k:any,v:any):boolean{return "
    "this.getAttribute(k)===v;}containsAttributes(a:$Attrs):boolean{for(let "
    "i=0;i<a.keys.length;i++)if(!this.containsAttribute(a.keys[i],a.values[i]))return "
    "false;return a.parent===null||this.parent===a.parent;} "
    "setResolveParent(p:any):void{this.parent=p;}getResolveParent():any{return "
    "this.parent;} "
    "clone():$Attrs{return new $Attrs(this);}copyAttributes():$Attrs{return "
    "this.clone();}isEqual(a:$Attrs):boolean{return "
    "this.getAttributeCount()===a.getAttributeCount()&&this.containsAttributes(a);}"
    "equals(a:any):boolean{return a instanceof $Attrs&&this.isEqual(a);} "
    "toString():string{let s='';for(let "
    "i=0;i<this.keys.length;i++)s+=this.keys[i]+'='+this.values[i]+' ';return s;}} "
    "class "
    "$Segment{array:any;offset:number;count:number;pos:number;partial:boolean=false; "
    "constructor(a:any=null,o:number=0,n:number=0){this.array=a;this.offset=o;this."
    "count=n;this.pos=o;} "
    "length():number{return "
    "this.count;}charAt(i:number):number{if(i<0||i>=this.count)throw new "
    "Error('StringIndexOutOfBoundsException');return this.array[this.offset+i];} "
    "subSequence(i:number,j:number):$Segment{if(i<0||j<i||j>this.count)throw new "
    "Error('StringIndexOutOfBoundsException');return new "
    "$Segment(this.array,this.offset+i,j-i);} "
    "clone():$Segment{const s=new "
    "$Segment(this.array,this.offset,this.count);s.pos=this.pos;s.partial=this.partial;"
    "return s;} "
    "setPartialReturn(b:boolean):void{this.partial=b;}isPartialReturn():boolean{return "
    "this.partial;} "
    "getIndex():number{return this.pos;}getBeginIndex():number{return "
    "this.offset;}getEndIndex():number{return this.offset+this.count;} "
    "current():number{return this.pos>=this.getEndIndex()?65535:this.array[this.pos];} "
    "setIndex(i:number):number{if(i<this.offset||i>this.getEndIndex())throw new "
    "Error('IllegalArgumentException');this.pos=i;return this.current();} "
    "first():number{return this.setIndex(this.offset);}last():number{return "
    "this.setIndex(this.count>0?this.getEndIndex()-1:this.offset);} "
    "next():number{if(this.pos<this.getEndIndex())this.pos++;return "
    "this.current();}previous():number{if(this.pos<=this.offset)return "
    "65535;this.pos--;return this.current();} "
    "toString():string{let v='';for(let "
    "i=0;i<this.count;i++)v+=String.fromCharCode(this.charAt(i));return v;}} "
    "class "
    "$TextPosition{pos:number;constructor(i:number){this.pos=i;}getOffset():number{"
    "return this.pos;}} "
    "class $TextContent{ "
    "s:string='\\n';marks:$TextPosition[]=[];constructor(capacity:number=10){if("
    "capacity<0)throw new Error('NegativeArraySizeException');} "
    "length():number{return "
    "this.s.length;}createPosition(i:number):$TextPosition{const p=new "
    "$TextPosition(i);this.marks.push(p);return p;} "
    "getString(i:number,n:number):string{if(i<0||n<0||i+n>this.length())throw new "
    "Error('BadLocationException');return this.s.slice(i,i+n);} "
    "getChars(i:number,n:number,v:$Segment):void{const s=this.getString(i,n);const "
    "a:number[]=[];for(let "
    "k=0;k<s.length;k++)a.push(s.charCodeAt(k));v.array=a;v.offset=0;v.count=n;v.pos=0;"
    "} "
    "insertString(i:number,v:string):void{if(i<0||i>=this.length())throw new "
    "Error('BadLocationException');this.s=this.s.slice(0,i)+v+this.s.slice(i);for(let "
    "k=0;k<this.marks.length;k++){const "
    "p=this.marks[k];if(p.pos>0&&p.pos>=i)p.pos+=v.length;}} "
    "remove(i:number,n:number):void{if(i<0||n<0||i+n>=this.length())throw new "
    "Error('BadLocationException');this.s=this.s.slice(0,i)+this.s.slice(i+n);for(let "
    "k=0;k<this.marks.length;k++){const "
    "p=this.marks[k];if(p.pos>i)p.pos=p.pos<i+n?i:p.pos-n;}}} "
    "class "
    "$TextElement{doc:any;parent:any;start:number;end:number;children:$TextElement[]=[]"
    ";attrs:$Attrs=new $Attrs(); "
    "constructor(d:any,p:any,i:number,j:number){this.doc=d;this.parent=p;this.start=i;"
    "this.end=j;} "
    "getDocument():any{return this.doc;}getParentElement():any{return "
    "this.parent;}getAttributes():$Attrs{return this.attrs;}isLeaf():boolean{return "
    "this.parent!==null&&this.children.length===0;} "
    "getName():string{return "
    "this.isLeaf()?'content':this.doc instanceof "
    "$PlainDoc?'paragraph':this.parent===null?'section':'paragraph';}getStartOffset():"
    "number{return "
    "this.start;}getEndOffset():number{return this.end;} "
    "getElementCount():number{return "
    "this.children.length;}getElement(i:number):any{return "
    "i<0||i>=this.children.length?null:this.children[i];} "
    "getElementIndex(i:number):number{for(let "
    "k=0;k<this.children.length;k++)if(i<this.children[k].end)return k;return "
    "this.children.length-1;}} "
#include "swing_element_iterator.h"
    "class $PlainDoc{ "
    "content:$TextContent;props:$Attrs=new "
    "$Attrs();root:$TextElement;priority:number=-1; "
    "constructor(c:$TextContent=new $TextContent()){this.content=c;this.root=new "
    "$TextElement(this,null,0,c.length());this.rebuild();} "
    "rebuild():void{const r=this.root;r.children=[];r.end=this.content.length();let "
    "start=0;for(let "
    "i=0;i<r.end;i++){if(this.content.s.charCodeAt(i)===10){r.children.push(new "
    "$TextElement(this,r,start,i+1));start=i+1;}}} "
    "getDefaultRootElement():$TextElement{return "
    "this.root;}getParagraphElement(i:number):$TextElement{return "
    "this.root.getElement(this.root.getElementIndex(i));} "
    "getLength():number{return "
    "this.content.length()-1;}getText(i:number,n:number,v?:$Segment):any{if(v==="
    "undefined)return this.content.getString(i,n);this.content.getChars(i,n,v);} "
    "insertString(i:number,v:string,a:any):void{if(v!==null&&v.length>0){this.content."
    "insertString(i,v);this.rebuild();}} "
    "remove(i:number,n:number):void{if(n>0){this.content.remove(i,n);this.rebuild();}}"
    "replace(i:number,n:number,v:string,a:any):void{this.remove(i,n);this.insertString("
    "i,v,a);} "
    "createPosition(i:number):$TextPosition{return "
    "this.content.createPosition(i);}getStartPosition():$TextPosition{return "
    "this.createPosition(0);}getEndPosition():$TextPosition{return "
    "this.createPosition(this.content.length());} "
    "getProperty(k:any):any{return "
    "this.props.getAttribute(k);}putProperty(k:any,v:any):void{if(v===null)this.props."
    "removeAttribute(k);else this.props.addAttribute(k,v);} "
    "setAsynchronousLoadPriority(i:number):void{this.priority=i<0?-1:i;}"
    "getAsynchronousLoadPriority():number{return this.priority;}} "
    "class "
    "$Tab{pos:number;alignment:number;leader:number;constructor(p:number,a:number=0,l:"
    "number=0){this.pos=p;this.alignment=a;this.leader=l;}getPosition():number{return "
    "this.pos;}getAlignment():number{return this.alignment;}getLeader():number{return "
    "this.leader;}equals(v:any):boolean{return v instanceof "
    "$Tab&&v.pos===this.pos&&v.alignment===this.alignment&&v.leader===this.leader;}} "
    "class "
    "$Tabs{tabs:$Tab[];constructor(t:$Tab[]){this.tabs=t===null?[]:t.slice();}"
    "getTabCount():number{return "
    "this.tabs.length;}getTab(i:number):$Tab{if(i<0||i>=this.tabs.length)throw new "
    "Error('IllegalArgumentException');return "
    "this.tabs[i];}getTabIndex(t:$Tab):number{for(let "
    "i=this.tabs.length-1;i>=0;i--)if(this.tabs[i]===t)return i;return "
    "-1;}getTabIndexAfter(x:number):number{for(let "
    "i=0;i<this.tabs.length;i++)if(this.tabs[i].pos>=x)return i;return "
    "-1;}getTabAfter(x:number):any{const i=this.getTabIndexAfter(x);return "
    "i<0?null:this.tabs[i];}equals(t:any):boolean{if(!(t instanceof "
    "$Tabs)||t.tabs.length!==this.tabs.length)return false;for(let "
    "i=0;i<this.tabs.length;i++)if(!this.tabs[i].equals(t.tabs[i]))return false;return "
    "true;}} ";

static const char styled_support[] =
    "class "
    "$StyleKey{name:string;constructor(n:string){this.name=n;}toString():string{return "
    "this.name;}} "
    "const "
    "$styleKeys=['family','size','bold','italic','underline','strikethrough','"
    "superscript','subscript','Alignment','bidiLevel','FirstLineIndent','LeftIndent','"
    "RightIndent','LineSpacing','SpaceAbove','SpaceBelow','foreground','background','"
    "TabSet'].map((n:string)=>new $StyleKey(n)); "
    "function $styleGet(k:any,d:any,a:$Attrs):any{const v=a.getAttribute(k);return "
    "v===null?d:v;} "
    "function $styleSet(k:any,a:$Attrs,v:any):void{a.addAttribute(k,v);} "
#include "swing_style_context.h"
    "class $StyledDoc{ createPosition(i:number):$TextPosition{return "
    "this.content.createPosition(i);} "
    "content:$TextContent=new $TextContent();root:$TextElement;styles:$Attrs=new "
    "$Attrs();runs:$Attrs[]=[new $Attrs()];paragraphs:any[]=[]; "
    "constructor(){this.root=new $TextElement(this,null,0,1);const a=new "
    "$Attrs();a.parent=this.addStyle('default',null);this.paragraphs.push(a);this."
    "rebuild();} "
    "addStyle(n:any,p:any):$Style{const a=new "
    "$Style(n,p);if(n!==null)this.styles.addAttribute(n,a);return a;} "
    "getStyle(n:string):any{return "
    "this.styles.getAttribute(n);}removeStyle(n:string):void{this.styles."
    "removeAttribute(n);}getStyleNames():$AttrNames{return "
    "this.styles.getAttributeNames();} "
    "getForeground(a:$Attrs):any{return $styleGet($styleKeys[16],new "
    "$AColor(0),a);}getBackground(a:$Attrs):any{return $styleGet($styleKeys[17],new "
    "$AColor(0),a);} "
    "getFont(a:$Attrs):$AFont{return new "
    "$AFont($styleGet($styleKeys[0],'Monospaced',a),($styleGet($styleKeys[2],false,a)?"
    "1:0)+($styleGet($styleKeys[3],false,a)?2:0),$styleGet($styleKeys[1],12,a));} "
    "getDefaultRootElement():$TextElement{return "
    "this.root;}getParagraphElement(i:number):$TextElement{return "
    "this.root.getElement(this.root.getElementIndex(i));} "
    "getCharacterElement(i:number):$TextElement{const "
    "p=this.getParagraphElement(i);return p.getElement(p.getElementIndex(i));} "
    "getLogicalStyle(i:number):any{return "
    "this.getParagraphElement(i).attrs.parent;}setLogicalStyle(i:number,a:any):void{"
    "this.getParagraphElement(i).attrs.parent=a;} "
    "getLength():number{return "
    "this.content.length()-1;}getText(i:number,n:number,v?:$Segment):any{if(v==="
    "undefined)return this.content.getString(i,n);this.content.getChars(i,n,v);} "
    "rebuild():void{const r=this.root;r.children=[];r.end=this.content.length();let "
    "start=0;for(let i=0;i<r.end;i++){if(this.content.s.charCodeAt(i)!==10)continue; "
    "const p=new "
    "$TextElement(this,r,start,i+1);p.attrs=this.paragraphs[i];r.children.push(p); "
    "while(start<=i){let "
    "end=start+1;while(end<=i&&this.runs[start].isEqual(this.runs[end]))end++;const "
    "e=new "
    "$TextElement(this,p,start,end);e.attrs=this.runs[start].clone();if(e.attrs.parent="
    "==null)e.attrs.parent=p.attrs;p.children.push(e);start=end;}}} "
    "insertString(i:number,v:string,a:any):void{if(v===null||v.length===0)return;this."
    "content.insertString(i,v);const attrs=a===null?new $Attrs():new $Attrs(a);const "
    "para=this.getParagraphElement(i).attrs; "
    "const runs=this.runs.slice(0,i);const pars=this.paragraphs.slice(0,i);for(let "
    "k=0;k<v.length;k++){runs.push(attrs);pars.push(v.charCodeAt(k)===10?para.clone():"
    "null);}this.runs=runs.concat(this.runs.slice(i));this.paragraphs=pars.concat(this."
    "paragraphs.slice(i));this.rebuild();} "
    "remove(i:number,n:number):void{if(n<=0)return;this.content.remove(i,n);this.runs."
    "splice(i,n);this.paragraphs.splice(i,n);this.rebuild();} "
    "replace(i:number,n:number,v:string,a:any):void{this.remove(i,n);this.insertString("
    "i,v,a);} "
    "setCharacterAttributes(i:number,n:number,a:$Attrs,replace:boolean):void{for(let "
    "k=i;k<i+n&&k<this.runs.length;k++){const b=replace?new "
    "$Attrs():this.runs[k].clone();b.addAttributes(a);this.runs[k]=b;}this.rebuild();} "
    "setParagraphAttributes(i:number,n:number,a:$Attrs,replace:boolean):void{const "
    "first=this.root.getElementIndex(i);const "
    "last=this.root.getElementIndex(n>0?i+n-1:i);for(let k=first;k<=last;k++){const "
    "p=this.root.children[k];if(replace)p.attrs=new "
    "$Attrs();p.attrs.addAttributes(a);this.paragraphs[p.end-1]=p.attrs;}this.rebuild()"
    ";}} ";
