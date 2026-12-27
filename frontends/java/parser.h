#ifndef ZIRAN_JAVA_PARSER_H
#define ZIRAN_JAVA_PARSER_H
#include "../../core/source.h"
const char *java_sdk_binary_name(const char *canonical);
Node *java_parse(Frontend *frontend, Source *source);
const char *const *java_network_sources(void);
#endif
