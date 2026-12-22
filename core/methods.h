#ifndef ZIRAN_COMPILER_METHODS_H
#define ZIRAN_COMPILER_METHODS_H

/* The methods of plain values that the engine runs through its method table.
 * CORE is the number of the neutral operation in METHOD_DEFINE. EXPORT names the
 * function in ziran/javascript/number-methods that converts other operands. */
typedef struct {
  const char *name, *export;
  unsigned core, length;
} SourceMethod;

static const SourceMethod source_methods[] = {{"valueOf", NULL, 1, 0},
                                              {"toString", "numberOperand", 2, 1},
                                              {"toFixed", "numberOperand", 3, 1},
                                              {"toExponential", "numberOperand", 4, 1},
                                              {"toPrecision", "numberOperand", 5, 1}};

enum { SOURCE_METHOD_COUNT = sizeof source_methods / sizeof *source_methods };

#endif
