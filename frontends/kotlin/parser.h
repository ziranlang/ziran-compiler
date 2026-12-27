#ifndef ZIRAN_KOTLIN_PARSER_H
#define ZIRAN_KOTLIN_PARSER_H
#include "../../core/source.h"
Node *kotlin_parse(Frontend *frontend, Source *source);
Node *kotlin_script_parse(Frontend *frontend, Source *source);
Node *kotlin_package_parse(Frontend *, Source *, const char **files, size_t count);
void compiler_kotlin_package(ZxRuntime *, const char *, const char *, SourceOverlay *,
                             int, const char **, size_t);
#endif
