/* Public JDK 21 tree node contracts. Keep child accessors on their own
 * interfaces: source and documentation nodes can have the same simple name
 * and expose different children. Emit only the contracts used by the unit. */
#define NODE(name, methods)                                                            \
  {#name, "$JavaNode" FAMILY #name,                                                    \
   "interface $JavaNode" FAMILY #name                                                  \
   " {getKind():any;accept(visitor:any,data:any):any;" methods "} "}

typedef struct {
  const char *name, *type, *definition;
} SourceNode;

#define FAMILY "Syntax"
static const SourceNode java_tree_nodes[] = {
    NODE(AnnotatedTypeTree, "getAnnotations():any;getUnderlyingType():any;"),
    NODE(AnnotationTree, "getAnnotationType():any;getArguments():any;"),
    NODE(ArrayAccessTree, "getExpression():any;getIndex():any;"),
    NODE(ArrayTypeTree, "getType():any;"),
    NODE(AssertTree, "getCondition():any;getDetail():any;"),
    NODE(AssignmentTree, "getVariable():any;getExpression():any;"),
    NODE(BinaryTree, "getLeftOperand():any;getRightOperand():any;"),
    NODE(BindingPatternTree, "getVariable():any;"),
    NODE(BlockTree, "isStatic():boolean;getStatements():any;"),
    NODE(BreakTree, "getLabel():any;"),
    NODE(CaseTree, "getCaseKind():any;getBody():any;getExpression():any;getExpressions("
                   "):any;getLabels():any;getGuard():any;getStatements():any;"),
    NODE(CatchTree, "getParameter():any;getBlock():any;"),
    NODE(ClassTree, "getPermitsClause():any;getModifiers():any;getSimpleName():any;"
                    "getTypeParameters():any;getExtendsClause():any;"
                    "getImplementsClause():any;getMembers():any;"),
    NODE(CompilationUnitTree,
         "getModule():any;getPackageAnnotations():any;getPackageName():any;getPackage()"
         ":any;getImports():any;getTypeDecls():any;getSourceFile():any;getLineMap():"
         "any;"),
    NODE(CompoundAssignmentTree, "getVariable():any;getExpression():any;"),
    NODE(ConditionalExpressionTree,
         "getCondition():any;getTrueExpression():any;getFalseExpression():any;"),
    NODE(ConstantCaseLabelTree, "getConstantExpression():any;"),
    NODE(ContinueTree, "getLabel():any;"),
    NODE(DeconstructionPatternTree, "getDeconstructor():any;getNestedPatterns():any;"),
    NODE(DoWhileLoopTree, "getCondition():any;getStatement():any;"),
    NODE(EnhancedForLoopTree,
         "getVariable():any;getExpression():any;getStatement():any;"),
    NODE(ErroneousTree, "getErrorTrees():any;"),
    NODE(ExportsTree, "getPackageName():any;getModuleNames():any;"),
    NODE(ExpressionStatementTree, "getExpression():any;"),
    NODE(ForLoopTree,
         "getInitializer():any;getCondition():any;getUpdate():any;getStatement():any;"),
    NODE(IdentifierTree, "getName():any;"),
    NODE(IfTree, "getCondition():any;getThenStatement():any;getElseStatement():any;"),
    NODE(ImportTree, "isStatic():boolean;getQualifiedIdentifier():any;"),
    NODE(InstanceOfTree, "getExpression():any;getType():any;getPattern():any;"),
    NODE(IntersectionTypeTree, "getBounds():any;"),
    NODE(LabeledStatementTree, "getLabel():any;getStatement():any;"),
    NODE(LambdaExpressionTree, "getParameters():any;getBody():any;getBodyKind():any;"),
    NODE(LiteralTree, "getValue():any;"),
    NODE(MemberReferenceTree, "getMode():any;getQualifierExpression():any;getName():"
                              "any;getTypeArguments():any;"),
    NODE(MemberSelectTree, "getExpression():any;getIdentifier():any;"),
    NODE(MethodInvocationTree,
         "getTypeArguments():any;getMethodSelect():any;getArguments():any;"),
    NODE(MethodTree, "getModifiers():any;getName():any;getReturnType():any;"
                     "getTypeParameters():any;getParameters():any;getReceiverParameter("
                     "):any;getThrows():any;getBody():any;getDefaultValue():any;"),
    NODE(ModifiersTree, "getFlags():any;getAnnotations():any;"),
    NODE(ModuleTree,
         "getAnnotations():any;getModuleType():any;getName():any;getDirectives():any;"),
    NODE(NewArrayTree, "getType():any;getDimensions():any;getInitializers():any;"
                       "getAnnotations():any;getDimAnnotations():any;"),
    NODE(NewClassTree, "getEnclosingExpression():any;getTypeArguments():any;"
                       "getIdentifier():any;getArguments():any;getClassBody():any;"),
    NODE(OpensTree, "getPackageName():any;getModuleNames():any;"),
    NODE(PackageTree, "getAnnotations():any;getPackageName():any;"),
    NODE(ParameterizedTypeTree, "getType():any;getTypeArguments():any;"),
    NODE(ParenthesizedTree, "getExpression():any;"),
    NODE(PatternCaseLabelTree, "getPattern():any;"),
    NODE(PrimitiveTypeTree, "getPrimitiveTypeKind():any;"),
    NODE(ProvidesTree, "getServiceName():any;getImplementationNames():any;"),
    NODE(RequiresTree,
         "isStatic():boolean;isTransitive():boolean;getModuleName():any;"),
    NODE(ReturnTree, "getExpression():any;"),
    NODE(StringTemplateTree,
         "getProcessor():any;getFragments():any;getExpressions():any;"),
    NODE(SwitchExpressionTree, "getExpression():any;getCases():any;"),
    NODE(SwitchTree, "getExpression():any;getCases():any;"),
    NODE(SynchronizedTree, "getExpression():any;getBlock():any;"),
    NODE(ThrowTree, "getExpression():any;"),
    NODE(TryTree,
         "getBlock():any;getCatches():any;getFinallyBlock():any;getResources():any;"),
    NODE(TypeCastTree, "getType():any;getExpression():any;"),
    NODE(TypeParameterTree, "getName():any;getBounds():any;getAnnotations():any;"),
    NODE(UnaryTree, "getExpression():any;"),
    NODE(UnionTypeTree, "getTypeAlternatives():any;"),
    NODE(UsesTree, "getServiceName():any;"),
    NODE(VariableTree, "getModifiers():any;getName():any;getNameExpression():any;"
                       "getType():any;getInitializer():any;"),
    NODE(WhileLoopTree, "getCondition():any;getStatement():any;"),
    NODE(WildcardTree, "getBound():any;"),
    NODE(YieldTree, "getValue():any;"),
    {NULL, NULL, NULL}};
#undef FAMILY
#define FAMILY "Doc"
static const SourceNode java_doctree_nodes[] = {
    NODE(AttributeTree, "getName():any;getValueKind():any;getValue():any;"),
    NODE(AuthorTree, "getName():any;getTagName():string;"),
    NODE(CommentTree, "getBody():string;"),
    NODE(DeprecatedTree, "getBody():any;getTagName():string;"),
    NODE(DocCommentTree, "getFullBody():any;getPreamble():any;getPostamble():any;"
                         "getFirstSentence():any;getBody():any;getBlockTags():any;"),
    NODE(DocRootTree, "getTagName():string;"),
    NODE(DocTypeTree, "getText():string;"),
    NODE(EndElementTree, "getName():any;"),
    NODE(EntityTree, "getName():any;"),
    NODE(ErroneousTree, "getDiagnostic():any;getBody():string;"),
    NODE(EscapeTree, "getBody():string;"),
    NODE(HiddenTree, "getBody():any;getTagName():string;"),
    NODE(IdentifierTree, "getName():any;"),
    NODE(IndexTree, "getSearchTerm():any;getDescription():any;getTagName():string;"),
    NODE(InheritDocTree, "getTagName():string;"),
    NODE(LinkTree, "getReference():any;getLabel():any;getTagName():string;"),
    NODE(LiteralTree, "getBody():any;getTagName():string;"),
    NODE(ParamTree, "isTypeParameter():boolean;getName():any;getDescription():any;"
                    "getTagName():string;"),
    NODE(ProvidesTree,
         "getServiceType():any;getDescription():any;getTagName():string;"),
    NODE(ReferenceTree, "getSignature():string;"),
    NODE(ReturnTree, "isInline():boolean;getDescription():any;getTagName():string;"),
    NODE(SeeTree, "getReference():any;getTagName():string;"),
    NODE(SerialDataTree, "getDescription():any;getTagName():string;"),
    NODE(SerialFieldTree,
         "getName():any;getType():any;getDescription():any;getTagName():string;"),
    NODE(SerialTree, "getDescription():any;getTagName():string;"),
    NODE(SinceTree, "getBody():any;getTagName():string;"),
    NODE(SnippetTree, "getAttributes():any;getBody():any;getTagName():string;"),
    NODE(SpecTree, "getURL():any;getTitle():any;getTagName():string;"),
    NODE(StartElementTree,
         "getName():any;getAttributes():any;isSelfClosing():boolean;"),
    NODE(SummaryTree, "getSummary():any;getTagName():string;"),
    NODE(SystemPropertyTree, "getPropertyName():any;getTagName():string;"),
    NODE(TextTree, "getBody():string;"),
    NODE(ThrowsTree,
         "getExceptionName():any;getDescription():any;getTagName():string;"),
    NODE(UnknownBlockTagTree, "getContent():any;getTagName():string;"),
    NODE(UnknownInlineTagTree, "getContent():any;getTagName():string;"),
    NODE(UsesTree, "getServiceType():any;getDescription():any;getTagName():string;"),
    NODE(ValueTree, "getFormat():any;getReference():any;getTagName():string;"),
    NODE(VersionTree, "getBody():any;getTagName():string;"),
    NODE(BlockTagTree, "getTagName():string;"),
    NODE(InlineTagTree, "getTagName():string;"),
    {NULL, NULL, NULL}};
#undef FAMILY
#undef NODE

static const char *source_node_contract(Java *j, const SourceNode *nodes,
                                        const char *name, const char *base) {
  for (const SourceNode *node = nodes; node->name; node++) {
    if (!strcmp(name, node->name)) {
      if (!lookup(j->source_nodes, node->type)) {
        declare(j, &j->source_nodes, node->type, node->definition, 1);
      }
      return node->type;
    }
  }
  return base;
}

static int source_node_type(const char *name) {
  return !strcmp(name, "$JavaTree") || !strcmp(name, "$JavaDocTree") ||
         !strncmp(name, "$JavaNode", 9);
}

static int source_node_list(const char *name) {
  static const char prefix[] = "java.util.List<(";
  if (!strcmp(name, "java.util.List<$Sequence>")) {
    return 1;
  }
  if (strncmp(name, prefix, sizeof prefix - 1)) {
    return 0;
  }
  const char *arg = name + sizeof prefix - 1;
  return !strcmp(arg, "$JavaTree|null)>") || !strcmp(arg, "$JavaDocTree|null)>") ||
         !strncmp(arg, "$JavaNode", 9);
}

/* JDK interface defaults apply only if the client supplies no override. */
static void source_node_defaults(Java *j, const char *type) {
  if (!strcmp(type, "$JavaNodeSyntaxCaseTree")) {
    if (!lookup(j->members, "getCaseKind")) {
      const char *kind =
          sdk_enum_member(j, "com.sun.source.tree.CaseTree.CaseKind", "STATEMENT");
      write_word(j, format(j, "getCaseKind():any{return %s;}", kind));
    }
    if (!lookup(j->members, "getBody")) {
      write_word(j, "getBody():any{return null;}");
    }
  } else if (!strcmp(type, "$JavaNodeSyntaxClassTree")) {
    if (!lookup(j->members, "getPermitsClause")) {
      j->sequences = 1;
      write_word(j, "getPermitsClause():any{const l=new "
                    "$Sequence('ArrayList');l.frozen=true;return l;}");
    }
  } else if (!strcmp(type, "$JavaNodeSyntaxCompilationUnitTree")) {
    if (!lookup(j->members, "getModule")) {
      write_word(j,
                 "getModule():any{throw new Error('UnsupportedOperationException');}");
    }
  } else if (!strcmp(type, "$JavaNodeDocValueTree")) {
    if (!lookup(j->members, "getFormat")) {
      write_word(j, "getFormat():any{return null;}");
    }
  } else if (!strcmp(type, "$JavaNodeDocReturnTree")) {
    if (!lookup(j->members, "isInline")) {
      write_word(j, "isInline():boolean{return false;}");
    }
  } else if (!strcmp(type, "$JavaNodeDocDocCommentTree")) {
    j->sequences = 1;
    if (!lookup(j->members, "getFullBody")) {
      write_word(j, "getFullBody():any{const l=new "
                    "$Sequence('ArrayList');l.addAll(this.getFirstSentence());l.addAll("
                    "this.getBody());return l;}");
    }
    if (!lookup(j->members, "getPreamble")) {
      write_word(j, "getPreamble():any{const l=new "
                    "$Sequence('ArrayList');l.frozen=true;return l;}");
    }
    if (!lookup(j->members, "getPostamble")) {
      write_word(j, "getPostamble():any{const l=new "
                    "$Sequence('ArrayList');l.frozen=true;return l;}");
    }
  }
}
