#ifndef ZIRAN_PASCALSCRIPT_PARSER_H
#define ZIRAN_PASCALSCRIPT_PARSER_H
#include "../../core/source.h"
int pascalscript_path(const char *path);
Node *pascalscript_parse(Source *source);
#endif
