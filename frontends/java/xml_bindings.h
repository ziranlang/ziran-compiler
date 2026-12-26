/* JAXP factories use the same in-memory cursor for DOM and SAX. */
static const char *xml_library_type(Java *j, const char *owner) {
  if (!strcmp(owner, "org.w3c.dom.bootstrap.DOMImplementationRegistry")) {
    if (j) {
      j->xml_dom = 1;
    }
    return "$DomRegistry";
  }
  return NULL;
}

static const char *xml_factory_call(Java *j) {
  Lexer look;
  const char *owner = "javax.xml.parsers.DocumentBuilderFactory";
  const char *method = sdk_call(j, owner, &look);
  const char *target = "$DomFactory";
  if (!method) {
    owner = "org.w3c.dom.bootstrap.DOMImplementationRegistry";
    method = sdk_call(j, owner, &look);
    if (!method || strcmp(method, "newInstance")) {
      return NULL;
    }
    target = "$DomRegistry";
  } else if (strcmp(method, "newInstance") && strcmp(method, "newDefaultInstance") &&
             strcmp(method, "newNSInstance") &&
             strcmp(method, "newDefaultNSInstance")) {
    return NULL;
  }
  while (j->l.token.start < look.token.start) {
    next(j);
  }
  j->xml_dom = 1;
  write_word(j, format(j, "%s.%s", target, method));
  arguments(j);
  return owner;
}

static void xml_prepare(Java *j) {
  if (j->xml_dom || j->xml_sax) {
    j->xml_stax_io = j->xml_stax = j->redirect = 1;
  }
}
