/* A source visitor dispatches directly to its node. The JDK simple visitors
 * funnel each specialized callback through the virtual defaultAction, so a
 * subclass can accumulate results without implementing the entire interface. */
static const char *source_visitor_type(Java *j, const char *owner) {
  if (!owner) {
    return NULL;
  }
  if (j->source_visitors && (!strcmp(owner, "javax.lang.model.element.Modifier") ||
                             !strcmp(owner, "javax.lang.model.type.TypeKind"))) {
    sdk_enum_member(j, owner, "values");
    return "$JdkEnum";
  }
  if (j->source_visitors && !strcmp(owner, "javax.lang.model.element.Name")) {
    return "($JavaModelName|null)";
  }
  if (j->source_visitors && !strcmp(owner, "javax.tools.Diagnostic")) {
    return "($JavaDiagnostic|null)";
  }
  if (j->source_visitors && !strcmp(owner, "javax.tools.JavaFileObject")) {
    return "($JavaSourceFile|null)";
  }
  if (!strcmp(owner, "com.sun.source.tree.LineMap")) {
    j->source_visitors |= 1;
    return "($JavaLineMap|null)";
  }
  if (strncmp(owner, "com.sun.source.", 15)) {
    return NULL;
  }

  if (sdk_enum(j, owner)) {
    sdk_enum_member(j, owner, "values");
    return "$JdkEnum";
  }
  /* Subinterfaces inherit the same node contract. Keep the two unrelated
   * families separate even for names shared by both (e.g. LiteralTree). */
  size_t n = strlen(owner);
  if (n > 4 && !strcmp(owner + n - 4, "Tree") && sdk_type_info(j, owner)) {
    if (!strncmp(owner, "com.sun.source.tree.", 20)) {
      j->source_visitors |= 1;
      return source_node_contract(j, java_tree_nodes, owner + 20, "$JavaTree");
    }
    if (!strncmp(owner, "com.sun.source.doctree.", 23)) {
      j->source_visitors |= 2;
      return source_node_contract(j, java_doctree_nodes, owner + 23, "$JavaDocTree");
    }
  }

  static const struct {
    const char *owner, *target;
    int family;
  } types[] = {
      {"com.sun.source.util.DocTreeScanner", "$JavaDocTreeScanner", 2 | 8},
      {"com.sun.source.util.TreeScanner", "$JavaTreeScanner", 1 | 4},
      {"com.sun.source.tree.Tree", "$JavaTree", 1},
      {"com.sun.source.tree.TreeVisitor", "$JavaTreeVisitor", 1},
      {"com.sun.source.util.SimpleTreeVisitor", "$JavaSimpleTreeVisitor", 1},
      {"com.sun.source.doctree.DocTree", "$JavaDocTree", 2},
      {"com.sun.source.doctree.DocTreeVisitor", "$JavaDocTreeVisitor", 2},
      {"com.sun.source.util.SimpleDocTreeVisitor", "$JavaSimpleDocTreeVisitor", 2},
  };

  for (size_t i = 0; i < sizeof types / sizeof *types; i++) {
    if (!strcmp(owner, types[i].owner)) {
      j->source_visitors |= types[i].family;
      return types[i].target;
    }
  }
  return NULL;
}

#define JAVA_VISITOR_CALL(method) #method "(tree:any,data:any):any;"
#define JAVA_VISITOR_DELEGATE(method)                                                  \
  #method "(tree:any,data:any):any{return this.defaultAction(tree,data);} "
#define JAVA_SIMPLE_VISITOR(tree, methods)                                             \
  "interface $Java" #tree "{getKind():any;accept(visitor:any,data:any):any;} "         \
  "interface $Java" #tree "Visitor{" methods(                                          \
      JAVA_VISITOR_CALL) "} "                                                          \
                         "class $JavaSimple" #tree "Visitor { "                        \
                         "DEFAULT_VALUE:any;constructor(value:any=null){this.DEFAULT_" \
                         "VALUE=value;} "                                              \
                         "defaultAction(node:any,data:any):any{return "                \
                         "this.DEFAULT_VALUE;} "                                       \
                         "visit(node:any,data:any):any{if(node===null)return "         \
                         "null;if(typeof node.accept==='function')return "             \
                         "node.accept(this,data);"                                     \
                         "const it=node.iterator();let "                               \
                         "last:any=null;while(it.hasNext())last=this.visit(it.next()," \
                         "data);return last;} " methods(JAVA_VISITOR_DELEGATE) "} "
#define JAVA_VISIT_METHODS(X)                                                          \
  X(visitCompilationUnit)                                                              \
  X(visitPackage)                                                                      \
  X(visitImport)                                                                       \
  X(visitClass)                                                                        \
  X(visitMethod)                                                                       \
  X(visitVariable)                                                                     \
  X(visitEmptyStatement)                                                               \
  X(visitBlock)                                                                        \
  X(visitDoWhileLoop)                                                                  \
  X(visitWhileLoop)                                                                    \
  X(visitForLoop)                                                                      \
  X(visitEnhancedForLoop)                                                              \
  X(visitLabeledStatement)                                                             \
  X(visitSwitch)                                                                       \
  X(visitSwitchExpression)                                                             \
  X(visitCase)                                                                         \
  X(visitSynchronized)                                                                 \
  X(visitTry)                                                                          \
  X(visitCatch)                                                                        \
  X(visitConditionalExpression)                                                        \
  X(visitIf)                                                                           \
  X(visitExpressionStatement)                                                          \
  X(visitBreak)                                                                        \
  X(visitContinue)                                                                     \
  X(visitReturn)                                                                       \
  X(visitThrow)                                                                        \
  X(visitAssert)                                                                       \
  X(visitMethodInvocation)                                                             \
  X(visitNewClass)                                                                     \
  X(visitNewArray)                                                                     \
  X(visitLambdaExpression)                                                             \
  X(visitParenthesized)                                                                \
  X(visitAssignment)                                                                   \
  X(visitCompoundAssignment)                                                           \
  X(visitUnary)                                                                        \
  X(visitBinary)                                                                       \
  X(visitTypeCast)                                                                     \
  X(visitInstanceOf)                                                                   \
  X(visitStringTemplate)                                                               \
  X(visitAnyPattern)                                                                   \
  X(visitBindingPattern)                                                               \
  X(visitDefaultCaseLabel)                                                             \
  X(visitConstantCaseLabel)                                                            \
  X(visitDeconstructionPattern)                                                        \
  X(visitPatternCaseLabel)                                                             \
  X(visitArrayAccess)                                                                  \
  X(visitMemberSelect)                                                                 \
  X(visitMemberReference)                                                              \
  X(visitIdentifier)                                                                   \
  X(visitLiteral)                                                                      \
  X(visitPrimitiveType)                                                                \
  X(visitArrayType)                                                                    \
  X(visitParameterizedType)                                                            \
  X(visitUnionType)                                                                    \
  X(visitIntersectionType)                                                             \
  X(visitTypeParameter)                                                                \
  X(visitWildcard)                                                                     \
  X(visitModifiers)                                                                    \
  X(visitAnnotation)                                                                   \
  X(visitAnnotatedType)                                                                \
  X(visitModule)                                                                       \
  X(visitExports)                                                                      \
  X(visitOpens)                                                                        \
  X(visitProvides)                                                                     \
  X(visitRequires)                                                                     \
  X(visitUses)                                                                         \
  X(visitErroneous)                                                                    \
  X(visitOther)                                                                        \
  X(visitYield)
static const char java_tree_visitor[] = JAVA_SIMPLE_VISITOR(Tree, JAVA_VISIT_METHODS);
#undef JAVA_VISIT_METHODS
#define JAVA_VISIT_METHODS(X)                                                          \
  X(visitAttribute)                                                                    \
  X(visitAuthor)                                                                       \
  X(visitComment)                                                                      \
  X(visitDeprecated)                                                                   \
  X(visitDocComment)                                                                   \
  X(visitDocRoot)                                                                      \
  X(visitDocType)                                                                      \
  X(visitEndElement)                                                                   \
  X(visitEntity)                                                                       \
  X(visitErroneous)                                                                    \
  X(visitEscape)                                                                       \
  X(visitHidden)                                                                       \
  X(visitIdentifier)                                                                   \
  X(visitIndex)                                                                        \
  X(visitInheritDoc)                                                                   \
  X(visitLink)                                                                         \
  X(visitLiteral)                                                                      \
  X(visitParam)                                                                        \
  X(visitProvides)                                                                     \
  X(visitReference)                                                                    \
  X(visitReturn)                                                                       \
  X(visitSee)                                                                          \
  X(visitSerial)                                                                       \
  X(visitSerialData)                                                                   \
  X(visitSerialField)                                                                  \
  X(visitSince)                                                                        \
  X(visitSnippet)                                                                      \
  X(visitSpec)                                                                         \
  X(visitStartElement)                                                                 \
  X(visitSummary)                                                                      \
  X(visitSystemProperty)                                                               \
  X(visitText)                                                                         \
  X(visitThrows)                                                                       \
  X(visitUnknownBlockTag)                                                              \
  X(visitUnknownInlineTag)                                                             \
  X(visitUses)                                                                         \
  X(visitValue)                                                                        \
  X(visitVersion)                                                                      \
  X(visitOther)
static const char java_doctree_visitor[] =
    JAVA_SIMPLE_VISITOR(DocTree, JAVA_VISIT_METHODS);
#undef JAVA_VISIT_METHODS
#undef JAVA_SIMPLE_VISITOR
#undef JAVA_VISITOR_CALL
#undef JAVA_VISITOR_DELEGATE

static const char java_source_references[] =
    "interface $JavaModelName "
    "{length():number;charAt(i:number):number;contentEquals(s:any):boolean;} "
    "interface $JavaDiagnostic "
    "{getCode():string;getPosition():number;getSource():any;} "
    "interface $JavaSourceFile {getName():string;getKind():any;toUri():any;} "
    "interface $JavaLineMap "
    "{getLineNumber(p:number):number;getColumnNumber(p:number):number;getPosition(l:"
    "number,c:number):number;getStartPosition(l:number):number;} ";
