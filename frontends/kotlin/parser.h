#ifndef ZIRAN_KOTLIN_PARSER_H
#define ZIRAN_KOTLIN_PARSER_H
#include "../../core/source.h"
Node *kotlin_parse(Source *source);
Node *kotlin_script_parse(Source *source);
#endif
