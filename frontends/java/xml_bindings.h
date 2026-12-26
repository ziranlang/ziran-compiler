#include "xml_sax_parser.h"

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
  static const char *const sax[] = {"javax.xml.parsers.SAXParserFactory",
                                    "org.xml.sax.helpers.XMLReaderFactory",
                                    "org.xml.sax.helpers.ParserFactory", NULL};
  for (int i = 0; sax[i]; i++) {
    const char *name = sdk_call(j, sax[i], &look);
    if (!name) {
      continue;
    }
    if (i == 0 ? (strcmp(name, "newInstance") && strcmp(name, "newDefaultInstance") &&
                  strcmp(name, "newNSInstance") && strcmp(name, "newDefaultNSInstance"))
               : strcmp(name, i == 1 ? "createXMLReader" : "makeParser")) {
      return NULL;
    }
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    j->xml_sax = j->throwables = 1;
    write_word(j, format(j, "%s.%s", xml_sax_type(sax[i]), name));
    arguments(j);
    return sax[i];
  }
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
  if (j->xml_sax) {
    wrap(j, 0, xml_sax_parser_support, "");
  }
  if (j->xml_dom || j->xml_sax) {
    j->xml_stax_io = j->xml_stax = j->redirect = 1;
  }
}
