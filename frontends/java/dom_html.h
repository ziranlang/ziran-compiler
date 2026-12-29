/* JDK 21 HTML element clients supply the element implementation. Use the
 * same DOM base contract for element views and direct node operations. */
#define HTML_TEXT(key) "get" #key "():string;set" #key "(v:string):void;"
#define HTML_INT(key) "get" #key "():number;set" #key "(v:number):void;"
#define HTML_FLAG(key) "get" #key "():boolean;set" #key "(v:boolean):void;"
#define HTML_ELEMENT(type, methods)                                                    \
  {#type, "$" #type, "interface $" #type " extends $HTMLElement {" methods "} "}
static const char dom_html_element[] =
    "interface $HTMLElement extends $DomNode {" HTML_TEXT(Id) HTML_TEXT(Title)
        HTML_TEXT(Lang) HTML_TEXT(Dir) HTML_TEXT(ClassName) "} ";

static const struct {
  const char *name, *type, *body;
} dom_html_types[] = {
    HTML_ELEMENT(HTMLAnchorElement,
                 HTML_TEXT(AccessKey) HTML_TEXT(Charset) HTML_TEXT(Coords)
                     HTML_TEXT(Href) HTML_TEXT(Hreflang) HTML_TEXT(Name) HTML_TEXT(Rel)
                         HTML_TEXT(Rev) HTML_TEXT(Shape) HTML_INT(TabIndex) HTML_TEXT(
                             Target) HTML_TEXT(Type) "blur():void;focus():void;"),
    HTML_ELEMENT(HTMLAppletElement,
                 HTML_TEXT(Align) HTML_TEXT(Alt) HTML_TEXT(Archive) HTML_TEXT(Code)
                     HTML_TEXT(CodeBase) HTML_TEXT(Height) HTML_TEXT(Hspace) HTML_TEXT(
                         Name) HTML_TEXT(Object) HTML_TEXT(Vspace) HTML_TEXT(Width)),
    HTML_ELEMENT(HTMLAreaElement, HTML_TEXT(AccessKey) HTML_TEXT(Alt) HTML_TEXT(Coords)
                                      HTML_TEXT(Href) HTML_FLAG(NoHref) HTML_TEXT(Shape)
                                          HTML_INT(TabIndex) HTML_TEXT(Target)),
    HTML_ELEMENT(HTMLBaseElement, HTML_TEXT(Href) HTML_TEXT(Target)),
    HTML_ELEMENT(HTMLBaseFontElement, HTML_TEXT(Color) HTML_TEXT(Face) HTML_TEXT(Size)),
    HTML_ELEMENT(HTMLBodyElement,
                 HTML_TEXT(ALink) HTML_TEXT(Background) HTML_TEXT(BgColor)
                     HTML_TEXT(Link) HTML_TEXT(Text) HTML_TEXT(VLink)),
    HTML_ELEMENT(HTMLBRElement, HTML_TEXT(Clear)),
    HTML_ELEMENT(HTMLDirectoryElement, HTML_FLAG(Compact)),
    HTML_ELEMENT(HTMLDivElement, HTML_TEXT(Align)),
    HTML_ELEMENT(HTMLDListElement, HTML_FLAG(Compact)),
    HTML_ELEMENT(HTMLFontElement, HTML_TEXT(Color) HTML_TEXT(Face) HTML_TEXT(Size)),
    HTML_ELEMENT(HTMLFrameElement,
                 HTML_TEXT(FrameBorder) HTML_TEXT(LongDesc) HTML_TEXT(MarginHeight)
                     HTML_TEXT(MarginWidth) HTML_TEXT(Name) HTML_FLAG(NoResize)
                         HTML_TEXT(Scrolling)
                             HTML_TEXT(Src) "getContentDocument():$DomNode;"),
    HTML_ELEMENT(HTMLFrameSetElement, HTML_TEXT(Cols) HTML_TEXT(Rows)),
    HTML_ELEMENT(HTMLHeadElement, HTML_TEXT(Profile)),
    HTML_ELEMENT(HTMLHeadingElement, HTML_TEXT(Align)),
    HTML_ELEMENT(HTMLHRElement,
                 HTML_TEXT(Align) HTML_FLAG(NoShade) HTML_TEXT(Size) HTML_TEXT(Width)),
    HTML_ELEMENT(HTMLHtmlElement, HTML_TEXT(Version)),
    HTML_ELEMENT(HTMLIFrameElement,
                 HTML_TEXT(Align) HTML_TEXT(FrameBorder) HTML_TEXT(Height)
                     HTML_TEXT(LongDesc) HTML_TEXT(MarginHeight) HTML_TEXT(MarginWidth)
                         HTML_TEXT(Name) HTML_TEXT(Scrolling) HTML_TEXT(Src)
                             HTML_TEXT(Width) "getContentDocument():$DomNode;"),
    HTML_ELEMENT(HTMLImageElement,
                 HTML_TEXT(LowSrc) HTML_TEXT(Name) HTML_TEXT(Align) HTML_TEXT(Alt)
                     HTML_TEXT(Border) HTML_TEXT(Height) HTML_TEXT(Hspace)
                         HTML_FLAG(IsMap) HTML_TEXT(LongDesc) HTML_TEXT(Src)
                             HTML_TEXT(UseMap) HTML_TEXT(Vspace) HTML_TEXT(Width)),
    HTML_ELEMENT(HTMLLIElement, HTML_TEXT(Type) HTML_INT(Value)),
    HTML_ELEMENT(HTMLLinkElement,
                 HTML_FLAG(Disabled) HTML_TEXT(Charset) HTML_TEXT(Href)
                     HTML_TEXT(Hreflang) HTML_TEXT(Media) HTML_TEXT(Rel) HTML_TEXT(Rev)
                         HTML_TEXT(Target) HTML_TEXT(Type)),
    HTML_ELEMENT(HTMLMenuElement, HTML_FLAG(Compact)),
    HTML_ELEMENT(HTMLMetaElement, HTML_TEXT(Content) HTML_TEXT(HttpEquiv)
                                      HTML_TEXT(Name) HTML_TEXT(Scheme)),
    HTML_ELEMENT(HTMLModElement, HTML_TEXT(Cite) HTML_TEXT(DateTime)),
    HTML_ELEMENT(HTMLOListElement, HTML_FLAG(Compact) HTML_INT(Start) HTML_TEXT(Type)),
    HTML_ELEMENT(HTMLOptGroupElement, HTML_FLAG(Disabled) HTML_TEXT(Label)),
    HTML_ELEMENT(HTMLParagraphElement, HTML_TEXT(Align)),
    HTML_ELEMENT(HTMLParamElement,
                 HTML_TEXT(Name) HTML_TEXT(Type) HTML_TEXT(Value) HTML_TEXT(ValueType)),
    HTML_ELEMENT(HTMLPreElement, HTML_INT(Width)),
    HTML_ELEMENT(HTMLQuoteElement, HTML_TEXT(Cite)),
    HTML_ELEMENT(HTMLScriptElement,
                 HTML_TEXT(Text) HTML_TEXT(HtmlFor) HTML_TEXT(Event) HTML_TEXT(Charset)
                     HTML_FLAG(Defer) HTML_TEXT(Src) HTML_TEXT(Type)),
    HTML_ELEMENT(HTMLStyleElement,
                 HTML_FLAG(Disabled) HTML_TEXT(Media) HTML_TEXT(Type)),
    HTML_ELEMENT(HTMLTableCaptionElement, HTML_TEXT(Align)),
    HTML_ELEMENT(HTMLTableCellElement,
                 "getCellIndex():number;" HTML_TEXT(Abbr) HTML_TEXT(Align)
                     HTML_TEXT(Axis) HTML_TEXT(BgColor) HTML_TEXT(Ch) HTML_TEXT(ChOff)
                         HTML_INT(ColSpan) HTML_TEXT(Headers) HTML_TEXT(Height)
                             HTML_FLAG(NoWrap) HTML_INT(RowSpan) HTML_TEXT(Scope)
                                 HTML_TEXT(VAlign) HTML_TEXT(Width)),
    HTML_ELEMENT(HTMLTableColElement,
                 HTML_TEXT(Align) HTML_TEXT(Ch) HTML_TEXT(ChOff) HTML_INT(Span)
                     HTML_TEXT(VAlign) HTML_TEXT(Width)),
    HTML_ELEMENT(HTMLTitleElement, HTML_TEXT(Text)),
    HTML_ELEMENT(HTMLUListElement, HTML_FLAG(Compact) HTML_TEXT(Type)),
};

#undef HTML_ELEMENT
#undef HTML_TEXT
#undef HTML_INT
#undef HTML_FLAG

static const char *dom_html_type(Java *j, const char *owner) {
  if (!owner || strncmp(owner, "org.w3c.dom.html.", 17)) {
    return NULL;
  }
  const char *name = owner + 17;
  if (!strcmp(name, "HTMLElement")) {
    j->xml_dom = j->dom_html = 1;
    return "$HTMLElement";
  }
  for (size_t i = 0; i < sizeof dom_html_types / sizeof *dom_html_types; i++) {
    if (!strcmp(name, dom_html_types[i].name)) {
      j->xml_dom = j->dom_html = 1;
      if (!lookup(j->html_elements, name)) {
        declare(j, &j->html_elements, dom_html_types[i].name, dom_html_types[i].body,
                0);
      }
      return dom_html_types[i].type;
    }
  }
  return NULL;
}
