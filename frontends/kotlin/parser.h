#ifndef ZIRAN_KOTLIN_PARSER_H
#define ZIRAN_KOTLIN_PARSER_H
#include "../../core/source.h"
Node *kotlin_parse(Frontend *frontend, Source *source);
Node *kotlin_script_parse(Frontend *frontend, Source *source);
Node *kotlin_package_parse(Frontend *, Source *, const char **files, size_t count);
#endif
