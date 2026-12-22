#ifndef ZIRAN_COMPILER_METHODS_H
#define ZIRAN_COMPILER_METHODS_H

/* The methods of plain values that the engine runs through its method table.
 * CORE is the number of the neutral operation in METHOD_DEFINE and holds the
 * receiver's kind above its low six bits. OPERANDS lists what the operation
 * takes: n a number or nothing, t a text, p a text but no pattern, o a text or nothing,
 * * any number of plain values and - none. EXPORT names the function of the kind's
 * library that converts other operands and receivers. */
typedef struct {
  const char *name, *export;
  unsigned core, length;
  const char *operands;
} SourceMethod;

enum { SOURCE_NUMBER_METHOD, SOURCE_TEXT_METHOD, SOURCE_METHOD_KINDS };

static const char *const source_method_owners[] = {"Number", "String"};
static const char *const source_method_libraries[] = {"javascript/number-methods",
                                                      "javascript/string-methods"};
static const char *const source_method_installers[] = {"installNumber", "installText"};

static const SourceMethod source_methods[] = {
    {"valueOf", 0, 1, 0, ""},
    {"toString", "numberOperand", 2, 1, "n"},
    {"toFixed", "numberOperand", 3, 1, "n"},
    {"toExponential", "numberOperand", 4, 1, "n"},
    {"toPrecision", "numberOperand", 5, 1, "n"},
    {"valueOf", 0, 65, 0, ""},
    {"toString", 0, 65, 0, ""},
    {"fixed", "fixedText", 64, 0, "-"},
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
    {"toLowerCase", "textReceiver", 85, 0, ""},
    {"toUpperCase", "textReceiver", 86, 0, ""},
    {"toLocaleLowerCase", "languageOperand", 87, 0, "-"},
    {"toLocaleUpperCase", "languageOperand", 88, 0, "-"},
    {"isWellFormed", "textReceiver", 89, 0, ""},
    {"toWellFormed", "textReceiver", 90, 0, ""},
    {"split", "textReceiver", 91, 2, ""},
    {"replace", "textReceiver", 92, 2, ""},
    {"replaceAll", "textReceiver", 93, 2, ""},
    {"match", "textReceiver", 94, 1, ""},
    {"matchAll", "textReceiver", 95, 1, ""},
    {"search", "textReceiver", 96, 1, ""}};

enum {
  SOURCE_METHOD_KIND = 64,
  SOURCE_METHOD_COUNT = sizeof source_methods / sizeof *source_methods
};

/* The file of a library's image that registers its methods. An importing program
 * adds the path of the image. */
#define METHOD_LIST_ID "package://ziran/methods"

#endif
