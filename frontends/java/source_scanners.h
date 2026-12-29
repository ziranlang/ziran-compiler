/* A node is scanned via accept. A list has its own accumulator, with no
 * reduction for the first element (even when that element returns null).
 * Keep getter calls interleaved with visits so node mutations are visible. */
#define JAVA_SCANNER_BASE                                                              \
  "scan(node:any,p:any):any{if(node===null)return null;"                               \
  "if(typeof node.accept==='function')return node.accept(this,p);"                     \
  "const it=node.iterator();if(!it.hasNext())return null;"                             \
  "let result:any=this.scan(it.next(),p);"                                             \
  "while(it.hasNext())result=this.reduce(this.scan(it.next(),p),result);"              \
  "return result;} reduce(fresh:any,prior:any):any{return fresh;} "
#define SCAN_NODE(name) "visit" #name "(node:any,p:any):any{"
#define SCAN_FIRST(a) "let r:any=this.scan(node.get" #a "(),p);"
#define SCAN_NEXT(a) "r=this.reduce(this.scan(node.get" #a "(),p),r);"
#define SCAN_END "return r;} "
#define SCAN_LEAF(name) SCAN_NODE(name) "return null;} "
#define SCAN_ONE(name, a) SCAN_NODE(name) SCAN_FIRST(a) SCAN_END
#define SCAN_TWO(name, a, b) SCAN_NODE(name) SCAN_FIRST(a) SCAN_NEXT(b) SCAN_END
#define SCAN_THREE(name, a, b, c)                                                      \
  SCAN_NODE(name) SCAN_FIRST(a) SCAN_NEXT(b) SCAN_NEXT(c) SCAN_END

// clang-format off
static const char java_doctree_scanner[] =
  "class $JavaDocTreeScanner { " JAVA_SCANNER_BASE
  SCAN_ONE(Attribute, Value)
  SCAN_ONE(Author, Name)
  SCAN_LEAF(Comment)
  SCAN_ONE(Deprecated, Body)
  SCAN_THREE(DocComment, FirstSentence, Body, BlockTags)
  SCAN_LEAF(DocRoot)
  SCAN_LEAF(DocType)
  SCAN_LEAF(EndElement)
  SCAN_LEAF(Entity)
  SCAN_LEAF(Erroneous)
  SCAN_LEAF(Escape)
  SCAN_ONE(Hidden, Body)
  SCAN_TWO(Index, SearchTerm, Description)
  SCAN_LEAF(Identifier)
  SCAN_LEAF(InheritDoc)
  SCAN_TWO(Link, Reference, Label)
  SCAN_ONE(Literal, Body)
  SCAN_TWO(Param, Name, Description)
  SCAN_TWO(Provides, ServiceType, Description)
  SCAN_LEAF(Reference)
  SCAN_ONE(Return, Description)
  SCAN_ONE(See, Reference)
  SCAN_ONE(Serial, Description)
  SCAN_ONE(SerialData, Description)
  SCAN_THREE(SerialField, Name, Type, Description)
  SCAN_ONE(Since, Body)
  SCAN_TWO(Snippet, Attributes, Body)
  SCAN_TWO(Spec, URL, Title)
  SCAN_ONE(StartElement, Attributes)
  SCAN_ONE(Summary, Summary)
  SCAN_LEAF(SystemProperty)
  SCAN_LEAF(Text)
  SCAN_TWO(Throws, ExceptionName, Description)
  SCAN_ONE(UnknownBlockTag, Content)
  SCAN_ONE(UnknownInlineTag, Content)
  SCAN_TWO(Uses, ServiceType, Description)
  SCAN_TWO(Value, Format, Reference)
  SCAN_ONE(Version, Body)
  SCAN_LEAF(Other)
  "} ";

static const char java_tree_scanner[] =
  "class $JavaTreeScanner { " JAVA_SCANNER_BASE
  SCAN_NODE(CompilationUnit)
    SCAN_FIRST(Package) SCAN_NEXT(Imports) SCAN_NEXT(TypeDecls) SCAN_NEXT(Module) SCAN_END
  SCAN_TWO(Package, Annotations, PackageName)
  SCAN_ONE(Import, QualifiedIdentifier)
  SCAN_NODE(Class)
    SCAN_FIRST(Modifiers) SCAN_NEXT(TypeParameters) SCAN_NEXT(ExtendsClause)
    SCAN_NEXT(ImplementsClause) SCAN_NEXT(PermitsClause) SCAN_NEXT(Members) SCAN_END
  SCAN_NODE(Method)
    SCAN_FIRST(Modifiers) SCAN_NEXT(ReturnType) SCAN_NEXT(TypeParameters)
    SCAN_NEXT(Parameters) SCAN_NEXT(ReceiverParameter) SCAN_NEXT(Throws) SCAN_NEXT(Body) SCAN_NEXT(DefaultValue) SCAN_END
  SCAN_NODE(Variable)
    SCAN_FIRST(Modifiers) SCAN_NEXT(Type) SCAN_NEXT(NameExpression) SCAN_NEXT(Initializer) SCAN_END
  SCAN_LEAF(EmptyStatement)
  SCAN_ONE(Block, Statements)
  SCAN_TWO(DoWhileLoop, Statement, Condition)
  SCAN_TWO(WhileLoop, Condition, Statement)
  SCAN_NODE(ForLoop)
    SCAN_FIRST(Initializer) SCAN_NEXT(Condition) SCAN_NEXT(Update) SCAN_NEXT(Statement) SCAN_END
  SCAN_THREE(EnhancedForLoop, Variable, Expression, Statement)
  SCAN_ONE(LabeledStatement, Statement)
  SCAN_TWO(Switch, Expression, Cases)
  SCAN_TWO(SwitchExpression, Expression, Cases)
  SCAN_NODE(Case)
    SCAN_FIRST(Labels) SCAN_NEXT(Guard)
  "if(node.getCaseKind().name()==='RULE'){" SCAN_NEXT(Body) "}else{"
    SCAN_NEXT(Statements) "}" SCAN_END
  SCAN_TWO(Synchronized, Expression, Block)
  SCAN_NODE(Try)
    SCAN_FIRST(Resources) SCAN_NEXT(Block) SCAN_NEXT(Catches) SCAN_NEXT(FinallyBlock) SCAN_END
  SCAN_TWO(Catch, Parameter, Block)
  SCAN_THREE(ConditionalExpression, Condition, TrueExpression, FalseExpression)
  SCAN_THREE(If, Condition, ThenStatement, ElseStatement)
  SCAN_ONE(ExpressionStatement, Expression)
  SCAN_LEAF(Break)
  SCAN_LEAF(Continue)
  SCAN_ONE(Return, Expression)
  SCAN_ONE(Throw, Expression)
  SCAN_TWO(Assert, Condition, Detail)
  SCAN_THREE(MethodInvocation, TypeArguments, MethodSelect, Arguments)
  SCAN_NODE(NewClass)
    SCAN_FIRST(EnclosingExpression) SCAN_NEXT(Identifier) SCAN_NEXT(TypeArguments)
    SCAN_NEXT(Arguments) SCAN_NEXT(ClassBody) SCAN_END
  SCAN_NODE(NewArray)
    SCAN_FIRST(Type) SCAN_NEXT(Dimensions) SCAN_NEXT(Initializers) SCAN_NEXT(Annotations)
  "const dims=node.getDimAnnotations().iterator();while(dims.hasNext())r=this.reduce(this.scan(dims.next(), p),r);" SCAN_END
  SCAN_TWO(LambdaExpression, Parameters, Body)
  SCAN_ONE(Parenthesized, Expression)
  SCAN_TWO(Assignment, Variable, Expression)
  SCAN_TWO(CompoundAssignment, Variable, Expression)
  SCAN_ONE(Unary, Expression)
  SCAN_TWO(Binary, LeftOperand, RightOperand)
  SCAN_TWO(TypeCast, Type, Expression)
  SCAN_NODE(InstanceOf)
    SCAN_FIRST(Expression)
  "if(node.getPattern()!==null){" SCAN_NEXT(Pattern) "}else{" SCAN_NEXT(Type) "}" SCAN_END
  SCAN_LEAF(AnyPattern)
  SCAN_TWO(StringTemplate, Processor, Expressions)
  SCAN_ONE(BindingPattern, Variable)
  SCAN_LEAF(DefaultCaseLabel)
  SCAN_ONE(ConstantCaseLabel, ConstantExpression)
  SCAN_ONE(PatternCaseLabel, Pattern)
  SCAN_TWO(DeconstructionPattern, Deconstructor, NestedPatterns)
  SCAN_TWO(ArrayAccess, Expression, Index)
  SCAN_ONE(MemberSelect, Expression)
  SCAN_TWO(MemberReference, QualifierExpression, TypeArguments)
  SCAN_LEAF(Identifier)
  SCAN_LEAF(Literal)
  SCAN_LEAF(PrimitiveType)
  SCAN_ONE(ArrayType, Type)
  SCAN_TWO(ParameterizedType, Type, TypeArguments)
  SCAN_ONE(UnionType, TypeAlternatives)
  SCAN_ONE(IntersectionType, Bounds)
  SCAN_TWO(TypeParameter, Annotations, Bounds)
  SCAN_ONE(Wildcard, Bound)
  SCAN_ONE(Modifiers, Annotations)
  SCAN_TWO(Annotation, AnnotationType, Arguments)
  SCAN_TWO(AnnotatedType, Annotations, UnderlyingType)
  SCAN_THREE(Module, Annotations, Name, Directives)
  SCAN_TWO(Exports, PackageName, ModuleNames)
  SCAN_TWO(Opens, PackageName, ModuleNames)
  SCAN_TWO(Provides, ServiceName, ImplementationNames)
  SCAN_ONE(Requires, ModuleName)
  SCAN_ONE(Uses, ServiceName)
  SCAN_LEAF(Other)
  SCAN_LEAF(Erroneous)
  SCAN_ONE(Yield, Value)
  "} ";
// clang-format on

#undef JAVA_SCANNER_BASE
#undef SCAN_NODE
#undef SCAN_FIRST
#undef SCAN_NEXT
#undef SCAN_END
#undef SCAN_LEAF
#undef SCAN_ONE
#undef SCAN_TWO
#undef SCAN_THREE
