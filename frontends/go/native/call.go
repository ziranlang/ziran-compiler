package main

import (
	"cmp"
	"fmt"
	"go/ast"
	"go/constant"
	"go/token"
	"go/types"
	"strings"
)

// These functions have a direct C form. The value is the C function name.
var direct = map[string]string{
	"math.Sqrt": "sqrt", "math.sqrt": "sqrt", "math.Abs": "fabs", "math.Floor": "floor",
	"math.Ceil": "ceil", "math.Trunc": "trunc", "math.Float64bits": "go_bits64",
	"math.Float64frombits": "go_from64", "math.Float32bits": "go_bits32", "math.Float32frombits": "go_from32",
}

type keeper func(types.Type, string) string

func (f *fn) call(e *ast.CallExpr, discard bool) string {
	fun := ast.Unparen(e.Fun)
	if tv := f.info.Types[fun]; tv.IsType() {
		// Conversions to a type parameter are not constant expressions, but
		// their operand can still be an untyped numeric constant. Round it
		// directly to the chosen type without an intermediate C conversion.
		if v := f.info.Types[e.Args[0]].Value; v != nil && basicInfo(f.t(e))&types.IsNumeric != 0 && basicInfo(f.t(e.Args[0]))&types.IsNumeric != 0 {
			if basicInfo(f.t(e))&types.IsComplex == 0 {
				v = constant.Real(v)
			}
			return f.constant(e.Pos(), v, f.t(e))
		}
		return f.conversion(e.Pos(), f.expr(e.Args[0]), f.t(e.Args[0]), f.t(e))
	} else if tv.IsBuiltin() {
		value := f.builtin(e, fun)
		if discard && !strings.HasSuffix(value, ")") {
			return ""
		}
		return value
	}
	value := f.callWith(e, func(_ types.Type, v string) string { return v }, f)
	if results := f.sigOf(fun).Results(); results.Len() == 0 || discard {
		return value
	}
	return f.tmp(f.t(e), value)
}

// Resolve only the supported constant Linux traps. Other raw syscalls must
// still produce a compile error, including calls through function values.
func (f *fn) callTarget(fun ast.Expr, args []ast.Expr) (*types.Func, string) {
	id, _ := fun.(*ast.Ident)
	if sel, ok := fun.(*ast.SelectorExpr); ok && f.info.Selections[sel] == nil {
		id = sel.Sel
	}
	if id != nil && id.Name == "Syscall6" && len(args) == 7 {
		if obj, ok := f.info.Uses[id].(*types.Func); ok && qualified(obj) == "syscall.Syscall6" {
			scope := obj.Pkg().Scope()
			trap := f.info.Types[args[0]].Value
			if trap != nil {
				for _, name := range []string{"SYS_RECVMMSG", "SYS_SENDMMSG"} {
					if n, ok := scope.Lookup(name).(*types.Const); ok && constant.Compare(trap, token.EQL, n.Val()) {
						batch := scope.Lookup("socketBatch").(*types.Func)
						return batch, f.g.functionAt(batch, nil, id.Pos())
					}
				}
				unsupported(id.Pos(), "unsupported Linux syscall.Syscall6 trap %s", trap)
			}
		}
	}
	return f.instanceOf(fun)
}

// callWith evaluates the function and operands of E in f, passes each through
// KEEP, and returns the call as an expression of INNER.
func (f *fn) callWith(e *ast.CallExpr, keep keeper, inner *fn) string {
	fun := ast.Unparen(e.Fun)
	if f.info.Types[fun].IsBuiltin() {
		panic("builtins are lowered by later")
	}
	sig := f.sigOf(fun)
	object, name := f.callTarget(fun, e.Args)
	if object != nil {
		if object.Pkg() != nil && object.Pkg().Path() == "encoding/json" && object.Signature().Recv() == nil && len(e.Args) > 0 && len(e.Args) == sig.Params().Len() {
			name = f.g.jsonCall(object, name, f.t(e.Args[len(e.Args)-1]))
		}
		if c := direct[object.FullName()]; c != "" {
			name = c
		}
		local := inner == f && sig.Variadic() && !e.Ellipsis.IsValid() && f.g.leaks(object, sig.Params().Len()-1) == stays
		return name + "(" + strings.Join(f.args(e, sig, keep, local, object), ", ") + ")"
	}
	if s, ok := fun.(*ast.SelectorExpr); ok {
		if chosen := f.info.Selections[s]; inner == f && chosen != nil && chosen.Kind() == types.MethodVal {
			t := f.t(s.X)
			method := f.lookupOn(t, chosen.Obj().(*types.Func), e.Pos())
			var receiver string
			target := method.Obj().(*types.Func).Signature().Recv()
			if !isInterface(t) && pointee(t) == nil && target != nil && pointee(target.Type()) != nil {
				receiver = f.place(s.X)
			} else {
				receiver = keep(t, f.operand(s.X))
			}
			mark, held := len(f.out), receiver
			args := f.args(e, sig, keep, false, nil)
			if len(f.out) > mark && (isInterface(t) || pointee(t) != nil) {
				f.hold2(mark, &held, t)
			}
			return inner.callMethod(e.Pos(), held, t, method, f.chosenTypes(s.Sel, method), args)
		}
	}
	// A deferred or concurrent method call binds its receiver now. Use
	// method value lowering to do any required dereferences and nil checks
	// before the call is registered, just as for an explicit method value.
	closure := keep(sig, f.tmp(sig, f.expr(fun)))
	inner.line("GO_CHECK(%s);", closure)
	args := f.args(e, sig, keep, false, nil)
	return fmt.Sprintf("%s(%s->code, %s)", f.g.shapeOf(sig).name, closure, strings.Join(append([]string{closure}, args...), ", "))
}

func (f *fn) args(e *ast.CallExpr, sig *types.Signature, keep keeper, local bool, target *types.Func) []string {
	params := sig.Params()
	if len(e.Args) == 1 && params.Len() > 0 {
		if tuple, ok := f.t(e.Args[0]).(*types.Tuple); ok {
			values, args := f.many(e.Args[0], tuple.Len()), []string{}
			last := params.Len()
			if sig.Variadic() {
				last--
			}
			for i := range last {
				args = append(args, keep(params.At(i).Type(), f.convert(values[i], tuple.At(i).Type(), params.At(i).Type())))
			}
			if sig.Variadic() {
				rest := params.At(last).Type()
				elem := under(rest).(*types.Slice).Elem()
				for i := last; i < len(values); i++ {
					values[i] = f.convert(values[i], tuple.At(i).Type(), elem)
				}
				args = append(args, keep(rest, f.packed(rest, values[last:], local)))
			}
			return args
		}
	}
	var args []string
	kind := func(i int) types.Type { return params.At(i).Type() }
	add := func(value func() string, t types.Type) {
		mark := len(f.out)
		v := value()
		if len(f.out) > mark {
			f.hold(mark, args, kind)
		}
		args = append(args, v)
	}
	for i := range params.Len() {
		t := kind(i)
		if sig.Variadic() && i == params.Len()-1 && !e.Ellipsis.IsValid() {
			add(func() string {
				var values []string
				elem := under(t).(*types.Slice).Elem()
				for _, a := range e.Args[i:] {
					mark := len(f.out)
					v := f.argumentValue(a, elem)
					if len(f.out) > mark {
						f.hold(mark, values, func(int) types.Type { return elem })
					}
					values = append(values, v)
				}
				return f.packed(t, values, local)
			}, t)
			break
		}
		add(func() string {
			// Borrow the string only for a proven read-only byte slice parameter.
			if c, ok := ast.Unparen(e.Args[i]).(*ast.CallExpr); ok && target != nil && len(c.Args) == 1 &&
				f.info.Types[c.Fun].IsType() && isBytes(f.t(c), types.Uint8) && isString(f.t(c.Args[0])) && f.g.readsBytes(target, i) {
				s := f.tmp(types.Typ[types.String], f.expr(c.Args[0]))
				return fmt.Sprintf("((%s){(void *)%s.p, %s.n, %s.n})", f.g.c(t), s, s, s)
			}
			return f.argumentValue(e.Args[i], t)
		}, t)
	}
	for i := range args {
		args[i] = keep(kind(i), args[i])
	}
	return args
}

// The data word of an interface can point at immutable static storage for
// a constant. No call, including a deferred call, needs a fresh heap box.
func (f *fn) argumentValue(e ast.Expr, to types.Type) string {
	from := f.t(e)
	value := f.expr(e)
	if isInterface(to) && f.info.Types[e].Value != nil && !isInterface(from) {
		from = types.Default(from)
		name := f.next("boxed")
		fmt.Fprintf(&f.g.data, "static const %s %s = %s;\n", f.g.c(from), name, value)
		return fmt.Sprintf("((GoAny){%s, (void *)&%s})", f.g.box(from), name)
	}
	return f.convert(value, from, to)
}

func (f *fn) packed(t types.Type, values []string, local bool) string {
	if len(values) == 0 {
		return f.g.zero(t)
	}
	name := f.next("t")
	elem := under(t).(*types.Slice).Elem()
	storage := f.g.allocate(elem, fmt.Sprint(len(values)))
	if local && sizes.Sizeof(elem) <= stackLimit/int64(len(values)) {
		storage = f.next("args")
		f.line("%s %s[%d];", f.g.c(elem), storage, len(values))
	}
	f.line("%s %s = {%s, %d, %d};", f.g.c(t), name, storage, len(values), len(values))
	for i, v := range values {
		f.line("%s.p[%d] = %s;", name, i, v)
	}
	return name
}

// chosenTypes binds the type parameters that a generic method itself declares.
func (f *fn) chosenTypes(name *ast.Ident, chosen *types.Selection) map[*types.TypeParam]types.Type {
	with := map[*types.TypeParam]types.Type{}
	params, args := chosen.Obj().(*types.Func).Origin().Signature().TypeParams(), f.info.Instances[name].TypeArgs
	for i := range params.Len() {
		with[params.At(i)] = subst(args.At(i), f.with)
	}
	return with
}

func (f *fn) callMethod(pos token.Pos, receiver string, t types.Type, chosen *types.Selection, with map[*types.TypeParam]types.Type, args []string) string {
	path := chosen.Index()
	value, at := f.field(receiver, t, path[:len(path)-1])
	method := chosen.Obj().(*types.Func)
	if isInterface(at) {
		sig := chosen.Type().(*types.Signature)
		if !simple(value) {
			value = f.tmp(at, value)
		}
		name := methodName(method)
		f.g.called[name] = true
		cache := f.next("cache")
		fmt.Fprintf(&f.g.data, "static GoCache %s;\n", cache)
		return fmt.Sprintf("%s(GO_METHOD(%s, %s, %s), %s)", f.g.shapeOf(sig).name, value, cache, literal(name),
			strings.Join(append([]string{value + ".data"}, args...), ", "))
	}
	for p, to := range receiverArgs(method, at) {
		if with == nil {
			with = map[*types.TypeParam]types.Type{}
		}
		with[p] = to
	}
	name := f.g.function(method, with)
	wants, has := pointee(method.Signature().Recv().Type()) != nil, pointee(at) != nil
	switch {
	case wants && !has:
		value = "&" + value
	case !wants && has:
		if !simple(value) {
			value = f.tmp(at, value)
		}
		f.line("GO_CHECK(%s);", value)
		value = "*" + value
	}
	return name + "(" + strings.Join(append([]string{value}, args...), ", ") + ")"
}

func (f *fn) manyTypes(e ast.Expr, n int) []types.Type {
	list := make([]types.Type, n)
	tuple := f.t(e).(*types.Tuple)
	for i := range list {
		list[i] = tuple.At(i).Type()
	}
	return list
}

// many evaluates an expression with N results.
func (f *fn) many(e ast.Expr, n int) []string {
	e = ast.Unparen(e)
	kinds := f.manyTypes(e, n)
	switch x := e.(type) {
	case *ast.CallExpr:
		value := f.call(x, false)
		list := make([]string, n)
		for i := range list {
			list[i] = fmt.Sprintf("%s.r%d", value, i)
		}
		return list
	case *ast.IndexExpr:
		m := f.mapIndex(x, true)
		c := f.g.c(m.t.Elem())
		found, value := f.next("found"), f.next("t")
		f.line("%s %s = %s;", c, value, f.g.zero(m.t.Elem()))
		f.line("%s *%s = %s;", c, found, m.find())
		f.line("if (%s) %s = *%s;", found, value, found)
		return []string{value, "(" + found + " != 0)"}
	case *ast.UnaryExpr:
		from := f.tmp(f.t(x.X), f.expr(x.X))
		value := f.tmp(kinds[0], f.g.zero(kinds[0]))
		ok := f.next("t")
		f.line("bool %s = go_receive(%s, &%s);", ok, from, value)
		return []string{value, ok}
	case *ast.TypeAssertExpr:
		value := f.tmp(f.t(x.X), f.expr(x.X))
		ok := f.next("t")
		f.line("bool %s = %s;", ok, f.holds(value, kinds[0]))
		result := f.tmp(kinds[0], f.g.zero(kinds[0]))
		if isInterface(kinds[0]) {
			f.line("if (%s) %s = %s;", ok, result, value)
		} else {
			f.line("if (%s) %s = %s;", ok, result, f.unbox(value, kinds[0]))
		}
		return []string{result, ok}
	}
	unsupported(e.Pos(), "%T with two results is not supported yet", e)
	return nil
}

func isBytes(t types.Type, kind types.BasicKind) bool {
	s, ok := under(t).(*types.Slice)
	if !ok {
		return false
	}
	b, ok := under(s.Elem()).(*types.Basic)
	return ok && b.Kind() == kind
}

func (f *fn) conversion(pos token.Pos, value string, from, to types.Type) string {
	if isNil(from) || isInterface(to) {
		return f.convert(value, from, to)
	}
	a, b := basicInfo(from), basicInfo(to)
	switch {
	case isString(to) && a&types.IsInteger != 0:
		return f.tmp(to, "go_text_of_rune("+value+")")
	case isString(to) && isBytes(from, types.Uint8):
		return f.tmp(to, "go_text_of_bytes("+f.sliceAs("GoBytes", from, value)+")")
	case isString(to) && isBytes(from, types.Int32):
		return f.tmp(to, "go_text_of_runes("+f.sliceAs("GoRunes", from, value)+")")
	case isString(from) && isBytes(to, types.Uint8):
		return slice(f.g.c(to), f.held("GoBytes", "go_bytes_of_text("+value+")"))
	case isString(from) && isBytes(to, types.Int32):
		return slice(f.g.c(to), f.held("GoRunes", "go_runes_of_text("+value+")"))
	case a&types.IsFloat != 0 && b&types.IsInteger != 0:
		if b&types.IsUnsigned != 0 {
			return fmt.Sprintf("((%s)go_unsigned(%s))", f.g.c(to), value)
		}
		return fmt.Sprintf("((%s)go_signed(%s))", f.g.c(to), value)
	case b&types.IsComplex != 0:
		v := f.tmp(from, value)
		return f.tmp(to, fmt.Sprintf("(%s){%s.re, %s.im}", f.g.c(to), v, v))
	case b&types.IsNumeric != 0:
		if _, pointer := under(from).(*types.Basic); pointer && f.g.c(from) == "void *" {
			return "((uint64_t)(uintptr_t)" + paren(value) + ")"
		}
		return "((" + f.g.c(to) + ")" + paren(value) + ")"
	}
	if _, ok := under(from).(*types.Slice); ok {
		of, pointer := pointee(to), true
		if of == nil {
			of, pointer = to, false
		}
		if array, ok := under(of).(*types.Array); ok {
			v := f.tmp(from, value)
			f.line("if (%s.n < %d) go_short_slice(%s.n, %d);", v, array.Len(), v, array.Len())
			if pointer {
				return fmt.Sprintf("((%s)%s.p)", f.g.c(to), v)
			}
			result := f.tmp(to, f.g.zero(to))
			if array.Len() > 0 {
				f.line("go_copy(&%s, %s.p, sizeof %s);", result, v, result)
			}
			return result
		}
	}
	if f.g.c(to) == "void *" && a&types.IsInteger != 0 {
		return "((void *)(uintptr_t)" + paren(value) + ")"
	}
	return f.recast(value, from, to)
}

func (f *fn) held(c, value string) string {
	name := f.next("t")
	f.line("%s %s = %s;", c, name, value)
	return name
}

// builtinArgs splits a multi-result operand exactly once. Synthetic
// identifiers let the ordinary builtin lowering see each result's type,
// including when a defer or go statement captures those values.
func (f *fn) builtinArgs(e *ast.CallExpr) *ast.CallExpr {
	if len(e.Args) != 1 {
		return e
	}
	tuple, ok := f.info.TypeOf(e.Args[0]).(*types.Tuple)
	if !ok {
		return e
	}
	call := *e
	call.Args = make([]ast.Expr, tuple.Len())
	f.info.Types[&call] = f.info.Types[e]
	for i, value := range f.many(e.Args[0], tuple.Len()) {
		t := subst(tuple.At(i).Type(), f.with)
		id := ast.NewIdent("result")
		v := types.NewVar(token.NoPos, nil, id.Name, t)
		f.info.Uses[id], f.info.Types[id] = v, types.TypeAndValue{Type: t}
		f.names[v], call.Args[i] = value, id
	}
	return &call
}

func (f *fn) builtin(e *ast.CallExpr, fun ast.Expr) string {
	e = f.builtinArgs(e)
	name := ""
	switch x := fun.(type) {
	case *ast.Ident:
		name = x.Name
	case *ast.SelectorExpr:
		name = "unsafe." + x.Sel.Name
	}
	arg := func(i int) string { return f.expr(e.Args[i]) }
	switch name {
	case "len", "cap":
		t := f.t(e.Args[0])
		if p := pointee(t); p != nil {
			f.line("(void)%s;", f.operand(e.Args[0]))
			return fmt.Sprintf("%dll", under(p).(*types.Array).Len())
		}
		value := f.operand(e.Args[0])
		switch u := under(t).(type) {
		case *types.Array:
			return fmt.Sprintf("%dll", u.Len())
		case *types.Map:
			return "go_map_len(" + value + ")"
		case *types.Slice:
			if name == "cap" {
				return value + ".c"
			}
		case *types.Chan:
			return "go_chan_" + name + "(" + value + ")"
		}
		if !strings.HasPrefix(value, "(GoString)") && !strings.HasPrefix(value, "GO_TEXT") {
			return value + ".n"
		}
		return "(" + value + ").n"
	case "real", "imag":
		return f.tmp(f.t(e.Args[0]), arg(0)) + map[string]string{"real": ".re", "imag": ".im"}[name]
	case "complex":
		re := arg(0)
		return f.tmp(f.t(e), fmt.Sprintf("(%s){%s, %s}", f.g.c(f.t(e)), re, arg(1)))
	case "append":
		return f.append(e)
	case "copy":
		to := f.tmp(f.t(e.Args[0]), arg(0))
		from := f.tmp(f.t(e.Args[1]), arg(1))
		n := f.tmp(types.Typ[types.Int], fmt.Sprintf("%s.n < %s.n ? %s.n : %s.n", to, from, to, from))
		f.line("go_move(%s.p, %s.p, %s * (int64_t)sizeof(*%s.p));", to, from, n, to)
		return n
	case "new":
		if tv := f.info.Types[e.Args[0]]; !tv.IsType() {
			t := pointee(f.t(e))
			return f.addressOf(f.convert(arg(0), f.t(e.Args[0]), t), t)
		}
		return f.tmp(f.t(e), f.g.allocate(pointee(f.t(e)), ""))
	case "make":
		t := f.t(e)
		switch u := under(t).(type) {
		case *types.Slice:
			n := f.tmp(types.Typ[types.Int], "(int64_t)"+paren(arg(1)))
			limit := n
			if len(e.Args) > 2 {
				limit = f.tmp(types.Typ[types.Int], "(int64_t)"+paren(arg(2)))
			}
			c := f.g.c(u.Elem())
			f.line("GO_MAKE(%s, %s, sizeof(%s));", n, limit, c)
			return f.tmp(t, fmt.Sprintf("(%s){%s, %s, %s}", f.g.c(t), f.g.allocate(u.Elem(), limit), n, limit))
		case *types.Map:
			size := "0"
			if len(e.Args) > 1 {
				size = arg(1)
			}
			return f.tmp(t, f.makeMap(u, size))
		}
		if u, ok := under(t).(*types.Chan); ok {
			room := "0"
			if len(e.Args) > 1 {
				room = arg(1)
			}
			return f.tmp(t, fmt.Sprintf("go_chan_new(sizeof(%s), %s)", f.g.c(u.Elem()), room))
		}
		unsupported(e.Pos(), "make of %s is not supported yet", t)
	case "close":
		return "go_close(" + arg(0) + ")"
	case "delete":
		u := under(f.t(e.Args[0])).(*types.Map)
		m := arg(0)
		if !simple(m) {
			m = f.tmp(u, m)
		}
		key := f.tmp(u.Key(), f.convert(arg(1), f.t(e.Args[1]), u.Key()))
		return fmt.Sprintf("go_map_delete(%s, &%s)", m, key)
	case "clear":
		if _, ok := under(f.t(e.Args[0])).(*types.Map); ok {
			return "go_map_clear(" + arg(0) + ")"
		}
		s := f.tmp(f.t(e.Args[0]), arg(0))
		return fmt.Sprintf("go_zero(%s.p, %s.n * (int64_t)sizeof(*%s.p))", s, s, s)
	case "min", "max":
		t := f.t(e)
		best := f.tmp(t, f.convert(arg(0), f.t(e.Args[0]), t))
		for i := 1; i < len(e.Args); i++ {
			next := f.tmp(t, f.convert(arg(i), f.t(e.Args[i]), t))
			op := map[string]string{"min": "<", "max": ">"}[name]
			switch {
			case isString(t):
				f.line("if (go_compare(%s, %s) %s 0) %s = %s;", next, best, op, best, next)
			case basicInfo(t)&types.IsFloat != 0:
				f.line("%s = go_%s(%s, %s);", best, name, best, next)
			default:
				f.line("if (%s %s %s) %s = %s;", next, op, best, best, next)
			}
		}
		return best
	case "panic":
		empty := types.NewInterfaceType(nil, nil)
		return "go_panic(" + f.convert(arg(0), f.t(e.Args[0]), empty) + ")"
	case "recover":
		return f.tmp(f.t(e), fmt.Sprintf("go_recover(%s)", cmp.Or(f.called, "0")))
	case "print", "println":
		f.line("go_flush();")
		empty := types.NewInterfaceType(nil, nil)
		for i := range e.Args {
			if i > 0 && name == "println" {
				f.line("go_trace_text(GO_TEXT(\" \", 1));")
			}
			t := f.t(e.Args[i])
			switch under(t).(type) {
			case *types.Slice:
				s := f.tmp(t, arg(i))
				f.line("fprintf(stderr, \"[%%lld/%%lld]\", (long long)%s.n, (long long)%s.c);", s, s)
				f.line("go_trace_address(%s.p);", s)
			case *types.Interface:
				v := f.tmp(t, arg(i))
				f.line("fputs(\"(\", stderr);")
				f.line("go_trace_address(%s.t);", v)
				f.line("fputs(\",\", stderr);")
				f.line("go_trace_address(%s.data);", v)
				f.line("fputs(\")\", stderr);")
			case *types.Pointer, *types.Map, *types.Chan, *types.Signature:
				f.line("go_trace_address(%s);", arg(i))
			default:
				if under(t) == types.Typ[types.UnsafePointer] {
					f.line("go_trace_address(%s);", arg(i))
					continue
				}
				if info := basicInfo(t); info&(types.IsFloat|types.IsComplex) != 0 {
					// Numbers print the way strconv formats them.
					name, bits := "FormatFloat", sizes.Sizeof(types.Default(t))*8
					wide := types.Typ[types.Float64]
					if info&types.IsComplex != 0 {
						name, wide = "FormatComplex", types.Typ[types.Complex128]
					}
					format := f.g.p.packages["strconv"].types.Scope().Lookup(name).(*types.Func)
					value := f.conversion(e.Pos(), arg(i), t, wide)
					f.line("go_trace_text(%s(%s, 'g', -1, %d));", f.g.function(format, nil), value, bits)
					continue
				}
				if isNil(t) {
					f.line("fputs(\"nil\", stderr);")
					continue
				}
				f.line("go_trace(%s);", f.convert(arg(i), t, empty))
			}
		}
		if name == "println" {
			return "go_trace_text(GO_TEXT(\"\\n\", 1))"
		}
		return "(void)(0)"
	case "unsafe.String":
		p := f.held("const uint8_t *", arg(0))
		n := f.tmp(types.Typ[types.Int], arg(1))
		f.line("go_check_unsafe(%s, %s, 1, true);", p, n)
		return fmt.Sprintf("((GoString){%s, %s})", p, n)
	case "unsafe.StringData", "unsafe.SliceData":
		s := f.tmp(f.t(e.Args[0]), arg(0))
		return "((" + f.g.c(f.t(e)) + ")" + s + ".p)"
	case "unsafe.Slice":
		p := arg(0)
		n := f.tmp(types.Typ[types.Int], arg(1))
		f.line("go_check_unsafe(%s, %s, sizeof(%s), false);", p, n, f.g.c(under(f.t(e)).(*types.Slice).Elem()))
		return f.tmp(f.t(e), fmt.Sprintf("(%s){%s, %s, %s}", f.g.c(f.t(e)), p, n, n))
	case "unsafe.Add":
		return fmt.Sprintf("((void *)((char *)%s + %s))", paren(arg(0)), arg(1))
	case "unsafe.Offsetof":
		// A generic struct's layout becomes known at instantiation. Sum
		// the offsets along the promoted field path without reading x.
		field := ast.Unparen(e.Args[0]).(*ast.SelectorExpr)
		t := f.t(field.X)
		if elem := pointee(t); elem != nil {
			t = elem
		}
		var offsets []string
		for _, i := range f.path(f.info.Selections[field], field) {
			s := under(t).(*types.Struct)
			offsets = append(offsets, fmt.Sprintf("offsetof(%s, %s)", f.g.c(t), fieldName(s, i)))
			t = s.Field(i).Type()
		}
		return "((uint64_t)(" + strings.Join(offsets, " + ") + "))"
	case "unsafe.Alignof":
		return fmt.Sprintf("((uint64_t)_Alignof(%s))", f.g.c(f.t(e.Args[0])))
	case "unsafe.Sizeof":
		return fmt.Sprintf("((uint64_t)sizeof(%s))", f.g.c(f.t(e.Args[0])))
	}
	unsupported(e.Pos(), "%s is not supported yet", name)
	return ""
}

// slice converts a saved slice header to another C type. Taking its address instead would
// keep the variable in memory.
func slice(c, held string) string {
	return fmt.Sprintf("((%s){(void *)%s.p, %s.n, %s.c})", c, held, held, held)
}

func (f *fn) sliceAs(c string, from types.Type, value string) string {
	return slice(c, f.tmp(from, value))
}

// grow ends a block that gives the slice S room for MORE elements.
func (f *fn) grow(s, more string, elem types.Type) {
	grown := f.next("t")
	f.line("GoSlice %s = go_grown(%s, %s, sizeof(%s), %t);", grown, slice("GoSlice", s), more, f.g.c(elem), pointerless(elem))
	f.line("%s.p = %s.p;", s, grown)
	f.line("%s.c = %s.c;", s, grown)
	f.line("}")
}

func (f *fn) append(e *ast.CallExpr) string {
	t := f.t(e)
	elem := under(t).(*types.Slice).Elem()
	s := f.tmp(t, f.convert(f.expr(e.Args[0]), f.t(e.Args[0]), t))
	if e.Ellipsis.IsValid() {
		from := f.t(e.Args[1])
		if isNil(from) {
			return s
		}
		more := f.tmp(from, f.expr(e.Args[1]))
		f.line("if (%s.n > %s.c - %s.n) {", more, s, s)
		f.grow(s, more+".n", elem)
		f.line("go_move(%s.p + %s.n, %s.p, %s.n * (int64_t)sizeof(%s));", s, s, more, more, f.g.c(elem))
		f.line("%s.n += %s.n;", s, more)
		return s
	}
	var values []string
	for _, a := range e.Args[1:] {
		mark := len(f.out)
		v := f.argumentValue(a, elem)
		if len(f.out) > mark {
			f.hold(mark, values, func(int) types.Type { return elem })
		}
		values = append(values, v)
	}
	if len(values) == 0 {
		return s
	}
	// Earlier stores may alias later operands in the same backing array.
	if len(values) > 1 {
		f.hold(len(f.out), values[1:], func(int) types.Type { return elem })
	}
	f.line("if (%d > %s.c - %s.n) {", len(values), s, s)
	f.grow(s, fmt.Sprint(len(values)), elem)
	for i, v := range values {
		f.line("%s.p[%s.n + %d] = %s;", s, s, i, v)
	}
	f.line("%s.n += %d;", s, len(values))
	return s
}
