#ifndef ZIRAN_COMPILER_METHODS_H
#define ZIRAN_COMPILER_METHODS_H

/* The methods of plain values that the engine runs through its method table.
 * CORE is the number of the neutral operation in METHOD_DEFINE and holds the
 * receiver's kind above its low six bits. OPERANDS lists what the operation
 * takes: n a number or nothing, t a text, p a text but no pattern, o a text or nothing,
 * f a text or a function, l an array or a numeric view, * any number of plain values,
 * a any value, + any number of them and - none. EXPORT names the function of the kind's
 * library that converts other operands and receivers. A numeric view's method has the
 * array's number plus 64; the engine adds it by itself where the image lists the
 * array's.
 */
typedef struct {
  const char *name, *export;
  unsigned core, length;
  const char *operands;
} SourceMethod;

enum {
  SOURCE_NUMBER_METHOD,
  SOURCE_TEXT_METHOD,
  SOURCE_ARRAY_METHOD,
  SOURCE_VIEW_METHOD,
  SOURCE_METHOD_KINDS
};

/* Views have a class for each format instead of an owner with a global name. */
static const char *const source_method_owners[] = {"Number", "String", "Array", ""};
static const char *const source_method_libraries[] = {
    "javascript/number-methods", "javascript/string-methods",
    "javascript/array-methods", "javascript/typed-array-methods"};

/* The methods that take patterns. Their functions are in ziran/javascript/regexp. */
enum { SOURCE_PATTERN_METHOD = 91, SOURCE_PATTERN_METHODS_END = 97 };

static inline int source_pattern_method(const SourceMethod *method) {
  return method->core >= SOURCE_PATTERN_METHOD &&
         method->core < SOURCE_PATTERN_METHODS_END;
}

static const SourceMethod source_methods[] = {
    {"valueOf", 0, 1, 0, ""},
    {"toString", "numberOperand", 2, 1, "n"},
    {"toFixed", "numberOperand", 3, 1, "n"},
    {"toExponential", "numberOperand", 4, 1, "n"},
    {"toPrecision", "numberOperand", 5, 1, "n"},
    {"valueOf", 0, 65, 0, ""},
    {"toString", 0, 65, 0, ""},
    {"fixed", "fixedText", 64, 0, "-"},
    {"anchor", "anchorText", 64, 1, "-"},
    {"big", "bigText", 64, 0, "-"},
    {"blink", "blinkText", 64, 0, "-"},
    {"bold", "boldText", 64, 0, "-"},
    {"fontcolor", "fontcolorText", 64, 1, "-"},
    {"fontsize", "fontsizeText", 64, 1, "-"},
    {"italics", "italicsText", 64, 0, "-"},
    {"link", "linkText", 64, 1, "-"},
    {"small", "smallText", 64, 0, "-"},
    {"strike", "strikeText", 64, 0, "-"},
    {"sub", "subText", 64, 0, "-"},
    {"sup", "supText", 64, 0, "-"},
    {"charCodeAt", "numberOperands", 66, 1, "n"},
    {"codePointAt", "numberOperands", 67, 1, "n"},
    {"charAt", "numberOperands", 68, 1, "n"},
    {"at", "numberOperands", 69, 1, "n"},
    {"slice", "numberOperands", 70, 2, "nn"},
    {"substring", "numberOperands", 71, 2, "nn"},
    {"substr", "numberOperands", 72, 2, "nn"},
    {"indexOf", "textOperand", 73, 1, "tn"},
    {"lastIndexOf", "textOperand", 74, 1, "tn"},
    {"includes", "partOperand", 75, 1, "pn"},
    {"startsWith", "partOperand", 76, 1, "pn"},
    {"endsWith", "partOperand", 77, 1, "pn"},
    {"concat", "textOperands", 78, 1, "*"},
    {"repeat", "numberOperands", 79, 1, "n"},
    {"padStart", "padOperands", 80, 1, "no"},
    {"padEnd", "padOperands", 81, 1, "no"},
    {"trim", "textReceiver", 82, 0, ""},
    {"trimStart", "textReceiver", 83, 0, ""},
    {"trimEnd", "textReceiver", 84, 0, ""},
    {"trimLeft", "textReceiver", 83, 0, ""},
    {"trimRight", "textReceiver", 84, 0, ""},
    {"toLowerCase", "textReceiver", 85, 0, ""},
    {"toUpperCase", "textReceiver", 86, 0, ""},
    {"toLocaleLowerCase", "languageOperand", 87, 0, "-"},
    {"toLocaleUpperCase", "languageOperand", 88, 0, "-"},
    {"isWellFormed", "textReceiver", 89, 0, ""},
    {"toWellFormed", "textReceiver", 90, 0, ""},
    {"split", "splitOperand", 91, 2, "on"},
    {"replace", "replaceOperand", 92, 2, "tf"},
    {"replaceAll", "replaceAllOperand", 93, 2, "tf"},
    {"match", "matchOperand", 94, 1, "-"},
    {"matchAll", "matchAllOperand", 95, 1, "-"},
    {"search", "searchOperand", 96, 1, "-"},
    {"keys", 0, 129, 0, ""},
    {"values", 0, 130, 0, ""},
    {"entries", 0, 131, 0, ""},
    {"at", "at", 132, 1, "n"},
    {"slice", "slice", 133, 2, "nn"},
    {"includes", "includes", 134, 1, "an"},
    {"indexOf", "indexOf", 135, 1, "an"},
    {"lastIndexOf", "lastIndexOf", 136, 1, "an"},
    {"find", "find", 137, 1, "aa"},
    {"findLast", "findLast", 138, 1, "aa"},
    {"findIndex", "findIndex", 139, 1, "aa"},
    {"findLastIndex", "findLastIndex", 140, 1, "aa"},
    {"every", "every", 141, 1, "aa"},
    {"some", "some", 142, 1, "aa"},
    {"filter", "filter", 143, 1, "aa"},
    {"forEach", "forEach", 144, 1, "aa"},
    {"map", "map", 145, 1, "aa"},
    {"flatMap", "flatMap", 146, 1, "aa"},
    {"reduce", "reduce", 147, 1, "aa"},
    {"reduceRight", "reduceRight", 148, 1, "aa"},
    {"flat", "flat", 149, 0, "n"},
    {"concat", "concat", 150, 1, "+"},
    {"with", "with", 151, 2, "na"},
    {"toReversed", "toReversed", 152, 0, ""},
    {"toSorted", "toSorted", 153, 1, "a"},
    {"toSpliced", "toSpliced", 154, 2, "nn+"},
    {"pop", "pop", 155, 0, ""},
    {"shift", "shift", 156, 0, ""},
    {"push", "push", 157, 1, "+"},
    {"unshift", "unshift", 158, 1, "+"},
    {"splice", "splice", 159, 2, "nn+"},
    {"reverse", "reverse", 160, 0, ""},
    {"sort", "sort", 161, 1, "a"},
    {"fill", "fill", 162, 1, "ann"},
    {"copyWithin", "copyWithin", 163, 2, "nnn"},
    {"join", "join", 164, 1, "o"},
    {"toString", "toString", 165, 0, ""},
    {"toLocaleString", "toLocaleString", 128, 0, "-"},
    {"at", "at", 196, 1, "n"},
    {"slice", "slice", 197, 2, "nn"},
    {"includes", "includes", 198, 1, "an"},
    {"indexOf", "indexOf", 199, 1, "an"},
    {"lastIndexOf", "lastIndexOf", 200, 1, "an"},
    {"filter", "filter", 207, 1, "aa"},
    {"map", "map", 209, 1, "aa"},
    {"with", "with", 215, 2, "na"},
    {"fill", "fill", 226, 1, "ann"},
    {"copyWithin", "copyWithin", 227, 2, "nnn"},
    {"join", "join", 228, 1, "o"},
    {"toLocaleString", "toLocaleString", 192, 0, "-"},
    {"subarray", "subarray", 232, 2, "nn"},
    {"set", "set", 233, 1, "ln"},
    {"toBase64", 0, 234, 0, "a"},
    {"toHex", 0, 235, 0, ""},
    {"setFromBase64", 0, 236, 1, "aa"},
    {"setFromHex", 0, 237, 1, "a"}};

enum {
  SOURCE_METHOD_KIND = 64,
  SOURCE_VIEW_ONLY = 232, /* From here on arrays have no method of the same name. */
  SOURCE_METHOD_COUNT = sizeof source_methods / sizeof *source_methods
};

/* The operations of keyed tables: every image that can make one lists those of its
 * class. CLASSES has a bit for the four of Map and Set, for WeakRef and for
 * FinalizationRegistry. */
enum {
  SOURCE_TABLE_METHOD = 256,
  SOURCE_TABLE_FILL = SOURCE_TABLE_METHOD + 14,
  SOURCE_TABLES = 1,
  SOURCE_REFERENCES = 2,
  SOURCE_REGISTRIES = 4
};

static const struct {
  const char *name;
  unsigned char length, classes;
} source_table_methods[] = {
    {"get", 1, SOURCE_TABLES},          {"set", 2, SOURCE_TABLES},
    {"add", 1, SOURCE_TABLES},          {"has", 1, SOURCE_TABLES},
    {"delete", 1, SOURCE_TABLES},       {"clear", 0, SOURCE_TABLES},
    {"size", 0, SOURCE_TABLES},         {"forEach", 1, SOURCE_TABLES},
    {"keys", 0, SOURCE_TABLES},         {"values", 0, SOURCE_TABLES},
    {"entries", 0, SOURCE_TABLES},      {"deref", 0, SOURCE_REFERENCES},
    {"register", 2, SOURCE_REGISTRIES}, {"unregister", 1, SOURCE_REGISTRIES}};

enum {
  SOURCE_TABLE_METHODS = sizeof source_table_methods / sizeof *source_table_methods
};

/* The file of a library's image that registers its methods. An importing program
 * adds the path of the image. */
#define METHOD_LIST_ID "package://ziran/methods"

/* The file of a library's image that starts what all its other files share. Every image
 * keeps its own. */
#define LIBRARY_START_ID "package://ziran/start"

#endif
