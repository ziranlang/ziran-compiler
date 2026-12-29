#ifndef ZIRAN_GO_PARSER_H
#define ZIRAN_GO_PARSER_H
#include "../../core/source.h"
Node *go_parse(Frontend *, Source *, const char **files, size_t count);
#endif
