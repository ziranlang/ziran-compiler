/* A chain of guards evaluates the selector once and leaves break/continue
 * targeting the enclosing Pascal loop even when a label is a range. */
static void case_statement(Parser *p) {
  Value selector = expression(p, 1);
  need(p, "of");
  if (selector.type->element || selector.type == &real) {
    fail(p, "invalid case selector");
  }
  Text id = fmt(p, "$case%u", ++p->serial);
  emit(p, fmt(p, "{const %s=%s;", id, selector.code));
  int first = 1;
  while (!at(p, "end") && !at(p, "else")) {
    emit(p, first ? "if(" : "else if(");
    first = 0;
    do {
      Value low = expression(p, 1);
      check(p, selector.type, low.type);
      if (take(p, "..")) {
        Value high = expression(p, 1);
        check(p, selector.type, high.type);
        emit(p, fmt(p, "(%s>=%s&&%s<=%s)", id, low.code, id, high.code));
      } else {
        emit(p, fmt(p, "%s===%s", id, low.code));
      }
      if (!take(p, ",")) {
        break;
      }
      emit(p, "||");
    } while (1);
    need(p, ":");
    emit(p, "){");
    statement(p);
    emit(p, "}");
    if (!at(p, "end") && !at(p, "else")) {
      need(p, ";");
    }
  }
  if (first) {
    fail(p, "expected case label");
  }
  if (take(p, "else")) {
    emit(p, "else{");
    sequence(p, "end");
    emit(p, "}");
  } else {
    need(p, "end");
  }
  emit(p, "}");
}
