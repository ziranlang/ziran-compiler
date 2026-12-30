package main

import (
	"fmt"
	"go/ast"
	"go/token"
	"go/types"
	"path/filepath"
	"sort"
	"strings"
)

type wrapperKey struct {
	of     *ctype
	method string
}

// An instance is one function to emit, with its type arguments chosen.
type instance struct {
	fn   *types.Func
	with map[*types.TypeParam]types.Type
	name string
}

type gen struct {
	p               *program
	serial          int
	records         map[string][]*ctype
	recordOrder     []*ctype
	descriptors     map[string][]*ctype
	descriptorOrder []*ctype
	wrappers        map[wrapperKey]string
	reflected       map[wrapperKey]string
	reflectCalls    bool
	makeCallback    string
	jsonCalls       map[string]string
	called          map[string]bool // Method names called through interfaces.
	declared        map[*types.Func]*ast.FuncDecl
	home            map[*types.Package]*pkg
	linked          map[string]*types.Func // Bodies given to other packages by go:linkname.
	instances       map[*types.Func][]*instance
	queue           []*instance
	globals         map[*types.Var]string
	values          map[string]string // Function name to its closure object.
	shapes          map[string]*shape
	shapeOrder      []*shape
	codes           int
	trees           map[ast.Node]map[ast.Node]ast.Node
	readOnly        map[paramKey]bool
	leaking         map[paramKey]level
	guess           map[paramKey]level // While functions that call each other are followed.
	followed        map[paramKey]bool
	prototypes      strings.Builder
	data            strings.Builder
	code            strings.Builder
}

// A fn emits one C function.
type fn struct {
	g        *gen
	info     *types.Info
	with     map[*types.TypeParam]types.Type
	sig      *types.Signature
	names    map[types.Object]string
	boxed    map[types.Object]bool // See findBoxed.
	results  []string
	named    bool
	deferred bool
	catches  bool     // A deferred call may recover from a panic.
	again    bool     // A goto may repeat any statement.
	hoisted  []string // Declarations for the start of the function.
	onStack  bool     // The next closure lives as long as the function.
	out      []string
	scopes   []*scope
	label    string
	frame    string  // The frame that owns deferred calls.
	called   string  // The frame that called this function, if it can recover.
	over     *yields // Set in the body of a loop over a function.
}

// A yields is the body of a loop over a function, emitted as a closure. Code
// that leaves the loop records how, returns false and lets the loop finish it.
type yields struct {
	exits []*ast.BranchStmt
	ret   bool
	bare  bool
}

// A scope is a statement that break or continue can leave.
type scope struct {
	label               string
	loop                bool
	breakTo, continueTo string
	breakUsed, nextUsed bool
	natural, body       bool
}

func compile(p *program, main *pkg, header string) []byte {
	g := &gen{p: p, records: map[string][]*ctype{}, descriptors: map[string][]*ctype{},
		wrappers: map[wrapperKey]string{}, shapes: map[string]*shape{}, called: map[string]bool{}, declared: map[*types.Func]*ast.FuncDecl{},
		home: map[*types.Package]*pkg{}, linked: map[string]*types.Func{}, instances: map[*types.Func][]*instance{},
		globals: map[*types.Var]string{}, values: map[string]string{},
		trees: map[ast.Node]map[ast.Node]ast.Node{}, leaking: map[paramKey]level{}, readOnly: map[paramKey]bool{}}
	var links [][3]string // Package, its name, the name elsewhere.
	for _, item := range p.order {
		g.home[item.types] = item
		for _, file := range item.files {
			for _, decl := range file.Decls {
				if f, ok := decl.(*ast.FuncDecl); ok {
					if object, ok := item.info.Defs[f.Name].(*types.Func); ok {
						g.declared[object] = f
					}
				}
			}
			for _, group := range file.Comments {
				for _, comment := range group.List {
					words := strings.Fields(comment.Text)
					if len(words) != 3 || words[0] != "//go:linkname" {
						continue
					}
					links = append(links, [3]string{item.ImportPath, words[1], words[2]})
				}
			}
		}
	}
	lookup := func(path, name string) *types.Func {
		if item := p.packages[path]; item != nil && item.types != nil {
			if object, ok := item.types.Scope().Lookup(name).(*types.Func); ok && g.declared[object] != nil && g.declared[object].Body != nil {
				return object
			}
		}
		return nil
	}
	// On the selected Go target, chacha8_stub.s contains a single jump
	// to the toolchain's Go implementation. Resolve it before lowering.
	if body := lookup("internal/chacha8rand", "block_generic"); body != nil {
		entry, _ := body.Pkg().Scope().Lookup("block").(*types.Func)
		if entry != nil && types.Identical(entry.Type(), body.Type()) {
			g.linked[qualified(entry)] = body
		}
	}
	for _, link := range links {
		dot := strings.LastIndexByte(link[2], '.')
		if dot < 0 {
			continue
		}
		if body := lookup(link[0], link[1]); body != nil {
			g.linked[link[2]] = body
		} else if body := lookup(link[2][:dot], link[2][dot+1:]); body != nil {
			g.linked[link[0]+"."+link[1]] = body
		}
	}
	failure := g.box(p.packages["runtime"].types.Scope().Lookup("errorString").Type())
	g.called["Error"], g.called["String"] = true, true

	// The runtime numbers its own two functions.
	enter, fire := g.shape("void", nil), g.shape("void", []string{"GoAny", "uint64_t", "int64_t"})
	enter.code, fire.code, g.codes = []string{"go_main"}, []string{"go_wake_sleeper"}, 2
	g.shape("GoString", nil)
	entry := g.function(main.types.Scope().Lookup("main").(*types.Func), nil)
	// Package initializers run in dependency order. An initializer without a
	// reachable use is dropped only from the standard library.
	var inits strings.Builder
	type pending struct {
		item *pkg
		init *types.Initializer
	}
	done := map[*types.Initializer]bool{}
	bodies := map[*types.Initializer]string{}
	var initFunctions = map[*pkg]string{}
	for _, item := range p.order {
		for _, file := range item.files {
			for _, decl := range file.Decls {
				if f, ok := decl.(*ast.FuncDecl); ok && f.Recv == nil && f.Name.Name == "init" {
					object := item.info.Defs[f.Name].(*types.Func)
					initFunctions[item] += "  " + g.function(object, nil) + "();\n"
				}
			}
		}
	}
	for again := true; again; {
		again = false
		g.drain()
		for _, item := range p.order {
			for _, init := range item.info.InitOrder {
				if done[init] {
					continue
				}
				wanted := !item.Standard
				for _, v := range init.Lhs {
					if g.globals[v] != "" {
						wanted = true
					}
				}
				if wanted {
					done[init], again = true, true
					bodies[init] = g.initializer(item, init)
				}
			}
		}
		if g.methods() {
			again = true
		}
	}
	for _, item := range p.order {
		for _, init := range item.info.InitOrder {
			inits.WriteString(bodies[init])
		}
		inits.WriteString(initFunctions[item])
	}

	var out, types_, described strings.Builder
	if g.makeCallback != "" {
		g.reflectMakers()
	}
	if g.reflectCalls {
		g.reflectDispatch()
	}
	g.describe(&described)
	runtime := p.packages["runtime"]
	used := func(name string) bool {
		fn, ok := runtime.types.Scope().Lookup(name).(*types.Func)
		return ok && len(g.instances[fn]) != 0
	}
	if used("Goexit") {
		header = "#define GO_HAS_EXIT 1\n" + header
	}
	if used("GOROOT") {
		root := filepath.Dir(filepath.Dir(runtime.Dir))
		header = "#define GO_DEFAULT_ROOT " + literal(root) + "\n" + header
	}
	fmt.Fprintf(&out, "/* Generated from Go by gonative. */\n%s\n", header)
	for _, r := range g.recordOrder {
		fmt.Fprintf(&out, "typedef struct %s %s;\n", r.name, r.name)
	}
	for _, r := range g.recordOrder {
		g.define(&types_, r)
	}
	out.WriteString(types_.String())
	out.WriteString(g.prototypes.String())
	out.WriteString(described.String())
	out.WriteString(g.data.String())
	out.WriteString(g.code.String())
	fmt.Fprintf(&out, "static const GoType *const go_error_type = %s;\n\nstatic void go_main(void *env) {\n  (void)env;\n%s  %s();\n}\n\n", failure, inits.String(), entry)
	for _, s := range g.shapeOrder {
		s.define(&out)
	}
	g.marks(&out)
	out.WriteString("int main(int argc, char **argv) {\n  static GoFunc start = {K_go_main};\n  go_argc = argc;\n  go_argv = argv;\n  go_schedule(&start);\n  go_flush();\n  return 0;\n}\n")
	return []byte(out.String())
}

// marks emits the function that shows the collector the variables of packages.
// A pointer is passed by value, so that it can stay in a slot of its own.
func (g *gen) marks(out *strings.Builder) {
	var lines []string
	for v, name := range g.globals {
		if pointerless(v.Type()) {
			continue
		}
		line := fmt.Sprintf("  go_mark_range((uint32_t)(uintptr_t)&%s, sizeof %s);\n", name, name)
		switch under(v.Type()).(type) {
		case *types.Pointer, *types.Map, *types.Chan, *types.Signature, *types.Basic:
			if !isString(v.Type()) {
				line = fmt.Sprintf("  go_mark((uint32_t)(uintptr_t)%s);\n", name)
			}
		}
		lines = append(lines, line)
	}
	sort.Strings(lines)
	fmt.Fprintf(out, "#ifdef GO_ON_ZX\nstatic void go_mark_globals(void) {\n%s  go_mark_range((uint32_t)(uintptr_t)go_parked, sizeof go_parked);\n}\n#endif\n\n", strings.Join(lines, ""))
}

func (g *gen) drain() {
	for len(g.queue) > 0 {
		next := g.queue[0]
		g.queue = g.queue[1:]
		g.emit(next)
	}
}

// methods emits interface entry points for boxed types whose method names are
// called through some interface.
func (g *gen) methods() bool {
	added := false
	for i := 0; i < len(g.descriptorOrder); i++ {
		d := g.descriptorOrder[i]
		if known := len(g.descriptorOrder); d.state < 2 && (d.boxed || d.state == 0) {
			d.state = 1
			if d.boxed {
				d.state = 2
			}
			g.related(d)
			added = added || len(g.descriptorOrder) > known
		}
		if d.boxed && g.reflected != nil && isInterface(d.go_) {
			iface := under(d.go_).(*types.Interface)
			for j := range iface.NumMethods() {
				m := iface.Method(j)
				key := wrapperKey{d, methodName(m)}
				if g.reflected[key] == "" {
					g.reflected[key] = ", 0, 0, " + g.box(methodSignature(nil, m.Signature())) + ", 0"
					added = true
				}
			}
		}
		if !d.boxed || isInterface(d.go_) {
			continue
		}
		set := types.NewMethodSet(d.go_)
		for j := range set.Len() {
			chosen := set.At(j)
			name := methodName(chosen.Obj())
			key := wrapperKey{d, name}
			reflect := g.reflected != nil && chosen.Obj().Exported()
			if (g.called[name] || reflect) && g.wrappers[key] == "" {
				g.wrappers[key] = g.wrapper(d.go_, chosen)
				added = true
			}
			if reflect && g.reflected[key] == "" {
				g.reflected[key] = g.reflectMethod(d.go_, chosen.Type().(*types.Signature), g.wrappers[key])
				added = true
			}
		}
	}
	return added
}

func (g *gen) wrapper(t types.Type, chosen *types.Selection) string {
	g.serial++
	name := fmt.Sprintf("w_%s_%d", mangle(chosen.Obj().Name()), g.serial)
	sig := chosen.Type().(*types.Signature)
	f := &fn{g: g, names: map[types.Object]string{}, sig: sig}
	receiver := "(*(" + g.c(t) + " *)data)"
	if pointee(t) != nil {
		receiver = "((" + g.c(t) + ")data)"
	} else if scalar(t) {
		receiver = "(*(" + g.c(t) + " *)data)"
	}
	params, args := []string{"void *data"}, []string{}
	for i := range sig.Params().Len() {
		params = append(params, fmt.Sprintf("%s a%d", g.c(sig.Params().At(i).Type()), i))
		args = append(args, fmt.Sprintf("a%d", i))
	}
	if !g.canRecover(chosen.Obj().(*types.Func)) {
		f.line("go_called = 0;")
	}
	call := f.callMethod(token.NoPos, receiver, t, chosen, nil, args)
	if sig.Results().Len() > 0 {
		call = "return " + call
	}
	f.line("%s;", call)
	head := fmt.Sprintf("static %s %s(%s)", g.result(sig), name, strings.Join(params, ", "))
	fmt.Fprintf(&g.prototypes, "%s;\n", head)
	fmt.Fprintf(&g.code, "%s {\n%s}\n\n", head, f.text())
	g.add(g.shapeOf(sig), name)
	return name
}

var builtIn = map[string]bool{
	"crypto/internal/constanttime.boolToUint8": true,
	"crypto/internal/fips140/sha256.block":     true,
}

// receiverArgs binds the type parameters of a method's receiver.
func receiverArgs(method *types.Func, receiver types.Type) map[*types.TypeParam]types.Type {
	params := method.Origin().Signature().RecvTypeParams()
	if params.Len() == 0 {
		return nil
	}
	if p := pointee(receiver); p != nil {
		receiver = p
	}
	args := types.Unalias(receiver).(*types.Named).TypeArgs()
	with := map[*types.TypeParam]types.Type{}
	for i := range params.Len() {
		with[params.At(i)] = args.At(i)
	}
	return with
}

// function names the C function of OBJECT with type arguments WITH.
func (g *gen) function(object *types.Func, with map[*types.TypeParam]types.Type) string {
	return g.functionAt(object, with, object.Pos())
}

// For declarations without an implementation, point at the use that made
// the function necessary, rather than the toolchain's declaration.
func (g *gen) functionAt(object *types.Func, with map[*types.TypeParam]types.Type, pos token.Pos) string {
	object = object.Origin()
	for _, old := range g.instances[object] {
		same := len(old.with) == len(with)
		for p, t := range with {
			same = same && types.Identical(old.with[p], t)
		}
		if same {
			return old.name
		}
	}
	g.serial++
	sig := object.Signature()
	path := ""
	if object.Pkg() != nil {
		path = mangle(object.Pkg().Path()) + "_"
	}
	name := fmt.Sprintf("%s%s_%d", path, mangle(object.Name()), g.serial)
	if object.Pkg() != nil && object.Pkg().Path() == "internal/reflectlite" {
		switch object.Name() {
		case "methodInfo":
			if g.reflected == nil {
				g.reflected = map[wrapperKey]string{}
			}
		case "makerCode":
			g.makeCallback = g.function(object.Pkg().Scope().Lookup("runMade").(*types.Func), nil)
		case "invoke":
			g.reflectCalls = true
		}
	}
	decl := g.declared[object]
	if decl == nil {
		unsupported(pos, "%s has no source", object.FullName())
	}
	// The runtime also has the functions that Go compilers build in.
	bodiless := decl.Body == nil || builtIn[qualified(object)]
	if body := g.linked[qualified(object)]; bodiless && body != nil {
		return g.functionAt(body, with, pos)
	}
	if bodiless {
		// The runtime provides functions that Go declares without a body.
		name = "gort_" + path + mangle(object.Name())
	}
	for _, wrong := range g.home[object.Pkg()].wrong {
		if decl.Pos() <= wrong.Pos && wrong.Pos < decl.End() {
			unsupported(wrong.Pos, "%s", wrong.Msg)
		}
	}
	made := &instance{object, with, name}
	g.instances[object] = append(g.instances[object], made)
	if bodiless {
		if n := sig.Results().Len(); n > 1 {
			// The runtime stores several results through pointers.
			given := name
			name = fmt.Sprintf("%s_%d", given, g.serial)
			made.name = name
			_, args := g.params(sig)
			for i := range n {
				args = append(args, fmt.Sprintf("&r.r%d", i))
			}
			head := g.head(made, sig)
			fmt.Fprintf(&g.prototypes, "%s;\n", head)
			fmt.Fprintf(&g.code, "%s {\n  %s r = {0};\n  %s(%s);\n  return r;\n}\n\n", head, g.result(sig), given, strings.Join(args, ", "))
		}
		return name
	}
	fmt.Fprintf(&g.prototypes, "%s;\n", g.head(made, sig))
	g.queue = append(g.queue, made)
	return name
}

func qualified(object *types.Func) string {
	if object.Pkg() == nil {
		return object.Name()
	}
	return object.Pkg().Path() + "." + object.Name()
}

func (g *gen) head(made *instance, sig *types.Signature) string {
	plainSig := subst(types.NewSignatureType(nil, nil, nil, sig.Params(), sig.Results(), sig.Variadic()), made.with).(*types.Signature)
	var params []string
	if r := sig.Recv(); r != nil {
		params = append(params, g.c(subst(r.Type(), made.with))+" p_recv")
	}
	for i := range plainSig.Params().Len() {
		params = append(params, fmt.Sprintf("%s p%d", g.c(plainSig.Params().At(i).Type()), i))
	}
	if len(params) == 0 {
		params = []string{"void"}
	}
	return fmt.Sprintf("static %s %s(%s)", g.result(plainSig), made.name, strings.Join(params, ", "))
}

func (g *gen) emit(made *instance) {
	// A type synthesized during lowering may have no position of its own.
	// Retain the enclosing declaration when reporting such failures.
	defer func() {
		if problem := recover(); problem != nil {
			if fail, ok := problem.(failure); ok && !fail.pos.IsValid() {
				unsupported(made.fn.Pos(), "in %s: %s", made.fn.FullName(), fail.why)
			}
			panic(problem)
		}
	}()
	decl, sig := g.declared[made.fn], made.fn.Signature()
	f := &fn{g: g, info: g.home[made.fn.Pkg()].info, with: made.with, sig: sig,
		names: map[types.Object]string{}, boxed: map[types.Object]bool{}}
	f.findBoxed(decl.Body)
	if r := sig.Recv(); r != nil && len(decl.Recv.List[0].Names) > 0 {
		f.param(f.info.Defs[decl.Recv.List[0].Names[0]], "p_recv")
	}
	f.body(decl.Type, decl.Body)
	fmt.Fprintf(&g.code, "%s {\n%s}\n\n", g.head(made, sig), f.text())
}

func (f *fn) body(kind *ast.FuncType, body *ast.BlockStmt) {
	index := 0
	for _, field := range kind.Params.List {
		if len(field.Names) == 0 {
			index++
		}
		for _, name := range field.Names {
			f.param(f.info.Defs[name], fmt.Sprintf("p%d", index))
			index++
		}
	}
	ast.Inspect(body, func(n ast.Node) bool {
		switch n := n.(type) {
		case *ast.FuncLit:
			return false
		case *ast.BranchStmt:
			f.again = f.again || n.Tok == token.GOTO
		case *ast.DeferStmt:
			f.deferred = true
			f.catches = f.catches || f.recovers(n.Call)
		}
		return true
	})
	if kind.Results != nil {
		for _, field := range kind.Results.List {
			for _, name := range field.Names {
				f.named = true
				object := f.info.Defs[name]
				if name.Name == "_" || object == nil {
					t := f.tmp(f.t(field.Type), f.g.zero(f.t(field.Type)))
					f.results = append(f.results, t)
					continue
				}
				if f.catches {
					f.boxed[object] = true
				}
				f.local(object, "")
				f.results = append(f.results, f.names[object])
			}
		}
	}
	if recovering(f.info, body) {
		f.called = "called"
		f.line("GoFrame *called = go_take_called();")
	}
	results := subst(f.sig.Results(), f.with).(*types.Tuple)
	if !f.deferred {
		f.block(body.List)
		if results.Len() > 0 && !ends(body.List) {
			f.line("go_unreachable();")
			f.line("return %s;", f.zeroResult(results))
		}
		return
	}
	// Results must survive the jump that recovers from a panic.
	if !f.named {
		for i := range results.Len() {
			t := results.At(i).Type()
			if !f.catches {
				f.results = append(f.results, f.tmp(t, f.g.zero(t)))
				continue
			}
			box := f.next("r")
			f.line("%s *%s = %s;", f.g.c(t), box, f.g.allocate(t, ""))
			f.results = append(f.results, "(*"+box+")")
		}
	}
	f.line("GoFrame frame;")
	f.frame = "&frame"
	if f.catches {
		f.line("jmp_buf jump;")
	}
	start := len(f.out)
	inside := f.apart(func() {
		if f.catches {
			f.line("go_enter(&frame, &jump);")
			f.line("if (_setjmp(jump) == 0) {")
		} else {
			f.line("go_enter(&frame, 0);")
			f.line("{")
		}
		f.block(body.List)
		f.line("goto done;")
		f.line("}")
	})
	f.out = append(append(f.out[:start], f.hoisted...), inside...)
	f.line("done:;")
	f.line("go_run_deferred(&frame);")
	f.returnResults(f.results, results)
}

// recovers tells whether the deferred CALL may recover from a panic. Only the
// deferred function itself can, not one that it calls.
func (f *fn) recovers(call *ast.CallExpr) bool {
	var body *ast.BlockStmt
	info := f.info
	fun := ast.Unparen(call.Fun)
	if index, ok := fun.(*ast.IndexExpr); ok {
		fun = ast.Unparen(index.X)
	}
	switch fun := fun.(type) {
	case *ast.FuncLit:
		body = fun.Body
	case *ast.Ident, *ast.SelectorExpr:
		name, ok := fun.(*ast.Ident)
		if !ok {
			name = fun.(*ast.SelectorExpr).Sel
		}
		if _, ok := info.Uses[name].(*types.Builtin); ok {
			return false
		}
		callee, ok := info.Uses[name].(*types.Func)
		if !ok {
			return true
		}
		return f.g.canRecover(callee)
	default:
		return true
	}
	return recovering(info, body)
}

// An indirect deferred call offers its frame to the concrete callee. If
// that body has no recover, discard the frame before calling any helpers.
// Interface forwarding and synthetic wrappers must preserve it.
func (g *gen) canRecover(callee *types.Func) bool {
	callee = callee.Origin()
	if recv := callee.Signature().Recv(); recv != nil && isInterface(recv.Type()) {
		return true
	}
	decl := g.declared[callee]
	return decl == nil || decl.Body != nil && recovering(g.home[callee.Pkg()].info, decl.Body)
}

// recovering tells whether BODY itself calls recover.
func recovering(info *types.Info, body *ast.BlockStmt) bool {
	found := false
	ast.Inspect(body, func(n ast.Node) bool {
		switch n := n.(type) {
		case *ast.FuncLit:
			return false
		case *ast.Ident:
			if b, ok := info.Uses[n].(*types.Builtin); ok && b.Name() == "recover" {
				found = true
			}
		}
		return !found
	})
	return found
}

func (f *fn) zeroResult(results *types.Tuple) string {
	if results.Len() == 1 {
		return f.g.zero(results.At(0).Type())
	}
	return "(" + f.g.c(plain(results)) + "){0}"
}

func (f *fn) returnResults(values []string, results *types.Tuple) {
	switch len(values) {
	case 0:
		f.line("return;")
	case 1:
		f.line("return %s;", values[0])
	default:
		f.line("return (%s){%s};", f.g.c(plain(results)), strings.Join(values, ", "))
	}
}

// pointerless tells whether the collector can skip values of type T.
func pointerless(t types.Type) bool {
	switch u := under(t).(type) {
	case *types.Basic:
		return u.Kind() != types.UnsafePointer && u.Info()&types.IsString == 0
	case *types.Array:
		return pointerless(u.Elem())
	case *types.Struct:
		for i := range u.NumFields() {
			if !pointerless(u.Field(i).Type()) {
				return false
			}
		}
		return true
	}
	return false
}

// allocate makes cleared memory for a T, or for COUNT of them.
func (g *gen) allocate(t types.Type, count string) string {
	size := "sizeof(" + g.c(t) + ")"
	if count != "" {
		size = count + " * (int64_t)" + size
	}
	if pointerless(t) {
		return "go_new_plain(" + size + ")"
	}
	return "go_new(" + size + ")"
}

func ends(list []ast.Stmt) bool {
	if len(list) == 0 {
		return false
	}
	_, ok := list[len(list)-1].(*ast.ReturnStmt)
	return ok
}

func (f *fn) t(e ast.Expr) types.Type { return types.Unalias(subst(f.info.TypeOf(e), f.with)) }

func (f *fn) next(stem string) string {
	f.g.serial++
	return fmt.Sprintf("%s_%d", stem, f.g.serial)
}

func (f *fn) line(format string, args ...any) { f.out = append(f.out, fmt.Sprintf(format, args...)) }

func (f *fn) text() string {
	var out strings.Builder
	for _, l := range f.out {
		out.WriteString("  ")
		out.WriteString(l)
		out.WriteByte('\n')
	}
	return out.String()
}

func (f *fn) tmp(t types.Type, value string) string {
	name := f.next("t")
	f.line("%s %s = %s;", f.g.c(t), name, value)
	return name
}

// apart runs EMIT and returns the lines it wrote instead of keeping them.
func (f *fn) apart(emit func()) []string {
	kept := f.out
	f.out = nil
	emit()
	lines := f.out
	f.out = kept
	return lines
}

func (f *fn) param(object types.Object, name string) {
	if object == nil || object.Name() == "_" {
		return
	}
	if f.boxed[object] {
		f.local(object, name)
	} else {
		f.names[object] = name
	}
}

// local declares a variable with VALUE, or with its zero value.
func (f *fn) local(object types.Object, value string) {
	t := subst(object.Type(), f.with)
	name := f.next("v_" + mangle(object.Name()))
	if value == "" {
		value = f.g.zero(t)
	}
	if f.boxed[object] {
		f.line("%s *%s = %s;", f.g.c(t), name, f.g.allocate(t, ""))
		f.line("*%s = %s;", name, value)
		name = "(*" + name + ")"
	} else {
		f.line("%s %s = %s;", f.g.c(t), name, value)
	}
	f.names[object] = name
}

func (g *gen) global(v *types.Var) string {
	if name := g.globals[v]; name != "" {
		return name
	}
	g.serial++
	name := fmt.Sprintf("g_%s_%d", mangle(v.Name()), g.serial)
	g.globals[v] = name
	fmt.Fprintf(&g.data, "static %s %s;\n", g.c(v.Type()), name)
	return name
}

func (g *gen) initializer(item *pkg, init *types.Initializer) string {
	f := &fn{g: g, info: item.info, sig: types.NewSignatureType(nil, nil, nil, nil, nil, false),
		names: map[types.Object]string{}, boxed: map[types.Object]bool{}}
	f.findBoxed(init.Rhs)
	if len(init.Lhs) == 1 {
		v := init.Lhs[0]
		value := f.convert(f.expr(init.Rhs), f.t(init.Rhs), v.Type())
		if v.Name() != "_" {
			f.line("%s = %s;", g.global(v), value)
		} else {
			f.line("(void)%s;", value)
		}
	} else {
		results := f.t(init.Rhs).(*types.Tuple)
		values := f.many(init.Rhs, len(init.Lhs))
		for i, v := range init.Lhs {
			if v.Name() != "_" {
				f.line("%s = %s;", g.global(v), f.convert(values[i], results.At(i).Type(), v.Type()))
			}
		}
	}
	name := f.next("init")
	fmt.Fprintf(&g.prototypes, "static void %s(void);\n", name)
	fmt.Fprintf(&g.code, "static void %s(void) {\n%s}\n\n", name, f.text())
	return "  " + name + "();\n"
}
