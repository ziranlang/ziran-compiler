#include "xml_metadata.h"
#include "xml_data.h"
#include "xml_path.h"
#include "xml_sax_parser.h"

/* JAXP factories use the same in-memory cursor for DOM and SAX. */
static const char *xml_library_type(Java *j, const char *owner) {
  if (!strncmp(owner, "javax.xml.datatype.", 19)) {
    static const char *const names[] = {"DatatypeFactory",         "Duration",
                                        "XMLGregorianCalendar",    "DatatypeConstants",
                                        "DatatypeConstants.Field", NULL};
    static const char *const types[] = {"$XmlData", "$XmlDuration", "$XmlDate", "any",
                                        "$XmlField"};
    for (int i = 0; names[i]; i++) {
      if (!strcmp(owner + 19, names[i])) {
        if (j) {
          j->xml_data = 1;
        }
        return types[i];
      }
    }
  }
  if (!strcmp(owner, "javax.xml.namespace.NamespaceContext")) {
    return "any";
  }
  if (!strncmp(owner, "javax.xml.xpath.", 16)) {
    static const char *const names[] = {"XPathFactory",
                                        "XPath",
                                        "XPathExpression",
                                        "XPathEvaluationResult",
                                        "XPathNodes",
                                        "XPathConstants",
                                        NULL};
    static const char *const types[] = {"$PathFactory", "$Path",      "$PathExpression",
                                        "$PathValue",   "$PathNodes", "any"};
    for (int i = 0; names[i]; i++) {
      if (!strcmp(owner + 16, names[i])) {
        if (j) {
          j->xml_path = 1;
        }
        return types[i];
      }
    }
  }
  if (!strcmp(owner, "org.w3c.dom.bootstrap.DOMImplementationRegistry")) {
    if (j) {
      j->xml_dom = 1;
    }
    return "$DomRegistry";
  }
  return NULL;
}

static const char *sdk_member(Java *j, const char *owner, Lexer *look);

static const char *xml_factory_call(Java *j) {
  Lexer look;
  const char *dt = "javax.xml.datatype.DatatypeFactory";
  const char *method_name = sdk_call(j, dt, &look);
  if (method_name && (!strcmp(method_name, "newInstance") ||
                      !strcmp(method_name, "newDefaultInstance"))) {
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    j->xml_data = 1;
    write_word(j, format(j, "$XmlData.%s", method_name));
    arguments(j);
    return dt;
  }
  const char *part = sdk_member(j, "javax.xml.datatype.DatatypeConstants", &look);
  if (part) {
    static const char *const units[] = {"YEARS",   "MONTHS",  "DAYS", "HOURS",
                                        "MINUTES", "SECONDS", NULL};
    for (int i = 0; units[i]; i++) {
      if (!strcmp(part, units[i])) {
        while (j->l.token.start < look.token.start) {
          next(j);
        }
        j->xml_data = 1;
        write_word(j, format(j, "new $XmlField(%d)", i));
        return "javax.xml.datatype.DatatypeConstants.Field";
      }
    }
  }

  const char *factory = "javax.xml.xpath.XPathFactory";
  const char *call = sdk_call(j, factory, &look);
  if (call && (!strcmp(call, "newInstance") || !strcmp(call, "newDefaultInstance"))) {
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    j->xml_path = 1;
    write_word(j, format(j, "$PathFactory.%s", call));
    arguments(j);
    return factory;
  }
  const char *field = sdk_member(j, "javax.xml.xpath.XPathConstants", &look);
  if (field && (!strcmp(field, "STRING") || !strcmp(field, "BOOLEAN") ||
                !strcmp(field, "NODE") || !strcmp(field, "NODESET") ||
                !strcmp(field, "NUMBER"))) {
    while (j->l.token.start < look.token.start) {
      next(j);
    }
    j->xml_stax = 1;
    write_word(
        j,
        format(j, "new $StaxName('http://www.w3.org/1999/XSL/Transform','%s')", field));
    return "javax.xml.namespace.QName";
  }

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
  if (j->xml_data) {
    j->xml_stax = j->big_numbers = 1;
    j->calendar |= 3;
    wrap(j, 0, xml_data_support, "");
  }
  if (j->xml_path) {
    j->xml_dom = 1;
    wrap(j, 0, xml_path_support, "");
  }
  if (j->xml_sax) {
    wrap(j, 0, xml_sax_parser_support, "");
  }
  if (j->xml_dom) {
    wrap(j, 0, xml_metadata_support, "");
  }
  if (j->xml_dom || j->xml_sax) {
    j->xml_stax_io = j->xml_stax = j->redirect = 1;
  }
}
