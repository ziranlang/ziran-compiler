package main

import (
	"fmt"
	"go/ast"
	"go/constant"
	"go/token"
	"go/types"
	"math"
	"strconv"
	"strings"
)

// capture runs EMIT, which returns an operand, and gives back the lines that
// the operand needs first.
func (f *fn) capture(emit func() string) (lines []string, value string) {
	lines = f.apart(func() { value = emit() })
	return
}

func (f *fn) constant(pos token.Pos, v constant.Value, t types.Type) string {
	if isInterface(t) {
		t = types.Default(t)
	}
	b, ok := under(t).(*types.Basic)
	if !ok {
		unsupported(pos, "constant of type %s", t)
	}
	info := b.Info()
	switch {
	case info&types.IsBoolean != 0:
		if constant.BoolVal(v) {
			return "1"
		}
		return "0"
	case info&types.IsString != 0:
		return literal(constant.StringVal(v))
	case info&types.IsInteger != 0:
		v = constant.ToInt(v)
		if info&types.IsUnsigned != 0 {
			n, _ := constant.Uint64Val(v)
			return fmt.Sprintf("%dull", n)
		}
		n, _ := constant.Int64Val(v)
		if n == math.MinInt64 {
			return "(-9223372036854775807ll - 1)"
		}
		if n < 0 {
			return fmt.Sprintf("(%dll)", n)
		}
		if n <= math.MaxInt32 && b.Kind() != types.Int && b.Kind() != types.Int64 && b.Kind() != types.UntypedInt {
			return strconv.FormatInt(n, 10)
		}
		return fmt.Sprintf("%dll", n)
	case info&types.IsFloat != 0:
		if b.Kind() == types.Float32 {
			n, _ := constant.Float32Val(v)
			return "(float)" + float(float64(n))
		}
		n, _ := constant.Float64Val(v)
		return float(n)
	case info&types.IsComplex != 0:
		re, _ := constant.Float64Val(constant.Real(v))
		im, _ := constant.Float64Val(constant.Imag(v))
		return fmt.Sprintf("(%s){%s, %s}", f.g.c(t), float(re), float(im))
	}
	unsupported(pos, "constant of type %s is not supported yet", t)
	return ""
}

func float(n float64) string {
	s := strconv.FormatFloat(n, 'g', 17, 64)
	if !strings.ContainsAny(s, ".e") {
		s += ".0"
	}
	if n < 0 {
		return "(" + s + ")"
	}
	return s
}

func literal(s string) string {
	if s == "" {
		return "(GoString){0}"
	}
	return fmt.Sprintf("GO_TEXT(%s, %d)", quote(s), len(s))
}

// discard evaluates a statement expression, whose value nobody reads.
func (f *fn) discard(e ast.Expr) string {
	if call, ok := ast.Unparen(e).(*ast.CallExpr); ok {
		return f.call(call, true)
	}
	return "(void)" + f.expr(e)
}

// expr returns a C operand for E after emitting the statements it needs.
func (f *fn) expr(e ast.Expr) string {
	tv := f.info.Types[e]
	if tv.Value != nil {
		return f.constant(e.Pos(), tv.Value, f.t(e))
	}
	switch e := e.(type) {
	case *ast.ParenExpr:
		return f.expr(e.X)
	case *ast.Ident:
		return f.ident(e)
	case *ast.BasicLit:
	case *ast.FuncLit:
		return f.literalFunction(e)
	case *ast.CompositeLit:
		return f.composite(e, f.t(e))
	case *ast.SelectorExpr:
		return f.selector(e)
	case *ast.IndexExpr:
		return f.index(e)
	case *ast.IndexListExpr:
		return f.function(e)
	case *ast.SliceExpr:
		return f.slice(e)
	case *ast.StarExpr:
		return f.place(e)
	case *ast.TypeAssertExpr:
		to := f.t(e)
		if tuple, ok := to.(*types.Tuple); ok {
			to = tuple.At(0).Type()
		}
		value := f.tmp(f.t(e.X), f.expr(e.X))
		f.line("if (!%s) go_assert_failed(%s, %s, %s);", f.holds(value, to), value, f.g.descriptor(f.t(e.X)), f.g.descriptor(to))
		if isInterface(to) {
			return value
		}
		return f.unbox(value, to)
	case *ast.CallExpr:
		return f.call(e, false)
	case *ast.UnaryExpr:
		return f.unary(e)
	case *ast.BinaryExpr:
		return f.binaryExpr(e)
	}
	unsupported(e.Pos(), "%T is not supported yet", e)
	return ""
}

func (f *fn) ident(e *ast.Ident) string {
	object := f.info.Uses[e]
	if object == nil {
		object = f.info.Defs[e]
	}
	switch o := object.(type) {
	case *types.Nil:
		return "0"
	case *types.Const:
		return f.constant(e.Pos(), o.Val(), f.t(e))
	case *types.Func:
		return f.function(e)
	case *types.Var:
		if name := f.names[o]; name != "" {
			return name
		}
		if o.Pkg() != nil && o.Parent() == o.Pkg().Scope() {
			return f.g.global(o)
		}
		unsupported(e.Pos(), "variable %s has no storage", e.Name)
	}
	unsupported(e.Pos(), "%s is not a value", e.Name)
	return ""
}

// instanceOf finds the function E names, with its type arguments.
func (f *fn) instanceOf(e ast.Expr) (*types.Func, string) {
	switch x := ast.Unparen(e).(type) {
	case *ast.IndexExpr:
		return f.instanceOf(x.X)
	case *ast.IndexListExpr:
		return f.instanceOf(x.X)
	case *ast.SelectorExpr:
		if f.info.Selections[x] == nil {
			return f.instanceOf(x.Sel)
		}
	case *ast.Ident:
		if object, ok := f.info.Uses[x].(*types.Func); ok {
			with := map[*types.TypeParam]types.Type{}
			params, args := object.Origin().Signature().TypeParams(), f.info.Instances[x].TypeArgs
			for i := range params.Len() {
				with[params.At(i)] = subst(args.At(i), f.with)
			}
			return object, f.g.functionAt(object, with, x.Pos())
		}
	}
	return nil, ""
}

func (f *fn) sigOf(e ast.Expr) *types.Signature { return under(f.t(e)).(*types.Signature) }

func (g *gen) params(sig *types.Signature) (params, args []string) {
	for i := range sig.Params().Len() {
		params = append(params, fmt.Sprintf("%s p%d", g.c(sig.Params().At(i).Type()), i))
		args = append(args, fmt.Sprintf("p%d", i))
	}
	return
}

// function makes a function value for a declared function.
func (f *fn) function(e ast.Expr) string {
	object, name := f.instanceOf(e)
	if object == nil {
		at := ast.Unparen(e)
		if x, ok := at.(*ast.IndexExpr); ok {
			at = ast.Unparen(x.X)
		} else if x, ok := at.(*ast.IndexListExpr); ok {
			at = ast.Unparen(x.X)
		}
		if s, ok := at.(*ast.SelectorExpr); ok && f.info.Selections[s] != nil {
			return f.method(s, f.sigOf(e))
		}
		unsupported(e.Pos(), "function value %s is not supported yet", types.ExprString(e))
	}
	if value := f.g.values[name]; value != "" {
		return value
	}
	sig := f.sigOf(e)
	params, args := f.g.params(sig)
	enter, body := f.next("enter"), name+"("+strings.Join(args, ", ")+")"
	if sig.Results().Len() > 0 {
		body = "return " + body
	}
	if !f.g.canRecover(object) {
		body = "go_called = 0;\n  " + body
	}
	head := fmt.Sprintf("static %s %s(%s)", f.g.result(sig), enter, strings.Join(append([]string{"void *env"}, params...), ", "))
	fmt.Fprintf(&f.g.prototypes, "%s;\n", head)
	fmt.Fprintf(&f.g.code, "%s {\n  (void)env;\n  %s;\n}\n\n", head, body)
	value := "(&" + enter + "_value)"
	fmt.Fprintf(&f.g.data, "static GoFunc %s_value = {K_%s};\n", enter, enter)
	f.g.add(f.g.shapeOf(sig), enter)
	f.g.values[name] = value
	return value
}

func (f *fn) literalFunction(e *ast.FuncLit) string {
	sig := f.sigOf(e)
	name, env := f.next("func"), f.next("env")
	inner := &fn{g: f.g, info: f.info, with: f.with, sig: f.info.TypeOf(e).(*types.Signature), names: map[types.Object]string{}, boxed: f.boxed}
	fields, stores := f.captured(inner, e.Body, env)
	if !recovering(f.info, e.Body) {
		inner.line("go_called = 0;")
	}
	inner.body(e.Type, e.Body)
	params, _ := f.g.params(sig)
	f.closure(name, env, fields, stores, f.g.result(sig), params, inner.text())
	return "(&" + env + "->head)"
}

func uses(info *types.Info, root ast.Node, object types.Object) bool {
	found := false
	ast.Inspect(root, func(n ast.Node) bool {
		if name, ok := n.(*ast.Ident); ok && info.Uses[name] == object {
			found = true
		}
		return !found
	})
	return found
}

func (f *fn) composite(e *ast.CompositeLit, t types.Type) string {
	if elem := pointee(t); elem != nil {
		return f.addressOf(f.composite(e, elem), elem)
	}
	inner := func(x ast.Expr, to types.Type) string {
		if literal, ok := x.(*ast.CompositeLit); ok && literal.Type == nil {
			return f.composite(literal, to)
		}
		return f.convert(f.expr(x), f.t(x), to)
	}
	switch u := under(t).(type) {
	case *types.Struct:
		if len(e.Elts) == 0 {
			return f.g.zero(t)
		}
		value := f.tmp(t, f.g.zero(t))
		for i, item := range e.Elts {
			if pair, ok := item.(*ast.KeyValueExpr); ok {
				// A key can name a field of an embedded struct.
				name := pair.Key.(*ast.Ident)
				_, path, _ := types.LookupFieldOrMethod(t, true, f.info.Uses[name].Pkg(), name.Name)
				at, of := value, t
				for _, step := range path {
					if elem := pointee(of); elem != nil {
						f.line("if (!%s) %s = %s;", at, at, f.g.allocate(elem, ""))
						at, of = at+"->", elem
					} else {
						at += "."
					}
					s := under(of).(*types.Struct)
					at, of = at+fieldName(s, step), s.Field(step).Type()
				}
				f.line("%s = %s;", at, inner(pair.Value, of))
				continue
			}
			field := u.Field(i)
			v := inner(item, field.Type())
			if field.Name() == "_" {
				f.line("(void)%s;", v)
			} else {
				f.line("%s.%s = %s;", value, fieldName(u, i), v)
			}
		}
		return value
	case *types.Map:
		value := f.tmp(t, f.makeMap(u, fmt.Sprint(len(e.Elts))))
		for _, item := range e.Elts {
			pair := item.(*ast.KeyValueExpr)
			key := f.tmp(u.Key(), inner(pair.Key, u.Key()))
			f.storeMap(&mapTarget{value, key, u}, inner(pair.Value, u.Elem()))
		}
		return value
	case *types.Array, *types.Slice:
		var elem types.Type
		at, size := int64(0), int64(0)
		type entry struct {
			at int64
			e  ast.Expr
		}
		var entries []entry
		for _, item := range e.Elts {
			if pair, ok := item.(*ast.KeyValueExpr); ok {
				at, _ = constant.Int64Val(constant.ToInt(f.info.Types[pair.Key].Value))
				item = pair.Value
			}
			entries = append(entries, entry{at, item})
			at++
			size = max(size, at)
		}
		target := ""
		value := f.next("t")
		if s, ok := u.(*types.Slice); ok {
			elem = s.Elem()
			// Constant tables of plain numbers and text need no code.
			f.line("%s %s = {%s, %d, %d};", f.g.c(t), value, f.g.allocate(elem, fmt.Sprint(size)), size, size)
			target = value + ".p"
		} else {
			elem = u.(*types.Array).Elem()
			f.line("%s %s = %s;", f.g.c(t), value, f.g.zero(t))
			target = value + ".v"
		}
		if static := f.table(entries2(len(entries), func(i int) (int64, ast.Expr) { return entries[i].at, entries[i].e }), elem, size); static != "" {
			f.line("go_copy(%s, %s, %d * (int64_t)sizeof(%s));", target, static, size, f.g.c(elem))
			return value
		}
		for _, item := range entries {
			f.line("%s[%d] = %s;", target, item.at, inner(item.e, elem))
		}
		return value
	}
	unsupported(e.Pos(), "literal of type %s is not supported yet", t)
	return ""
}

type placed struct {
	at int64
	e  ast.Expr
}

func entries2(n int, get func(int) (int64, ast.Expr)) []placed {
	list := make([]placed, n)
	for i := range list {
		list[i].at, list[i].e = get(i)
	}
	return list
}

// table writes constant numeric elements as static data.
func (f *fn) table(entries []placed, elem types.Type, size int64) string {
	if len(entries) < 4 || basicInfo(elem)&types.IsNumeric == 0 {
		return ""
	}
	values := make([]string, size)
	for i := range values {
		values[i] = "0"
	}
	for _, item := range entries {
		tv := f.info.Types[item.e]
		if tv.Value == nil {
			return ""
		}
		values[item.at] = f.constant(item.e.Pos(), tv.Value, elem)
	}
	name := f.next("table")
	fmt.Fprintf(&f.g.data, "static const %s %s[] = {%s};\n", f.g.c(elem), name, strings.Join(values, ", "))
	return name
}

func (f *fn) makeMap(u *types.Map, size string) string {
	return fmt.Sprintf("go_map_new(%s, %s, %s)", f.g.descriptor(u.Key()), f.g.descriptor(u.Elem()), size)
}

func (f *fn) addressOf(value string, t types.Type) string {
	p := f.next("p")
	f.line("%s *%s = %s;", f.g.c(t), p, f.g.allocate(t, ""))
	f.line("*%s = %s;", p, value)
	return p
}

// field follows a selection path from VALUE of type T.
func (f *fn) field(value string, t types.Type, path []int) (string, types.Type) {
	for _, i := range path {
		if elem := pointee(t); elem != nil {
			if !strings.HasPrefix(value, "t_") && !strings.HasPrefix(value, "p") || strings.ContainsAny(value, ".-*(") {
				value = f.tmp(t, value)
			}
			f.line("GO_CHECK(%s);", value)
			value, t = value+"->", elem
		} else {
			value += "."
		}
		s := under(t).(*types.Struct)
		value, t = value+fieldName(s, i), s.Field(i).Type()
	}
	return value, t
}

func (f *fn) selector(e *ast.SelectorExpr) string {
	s := f.info.Selections[e]
	if s == nil {
		switch o := f.info.Uses[e.Sel].(type) {
		case *types.Var:
			return f.g.global(o)
		case *types.Func:
			return f.function(e.Sel)
		}
		unsupported(e.Pos(), "%s is not a value", e.Sel.Name)
	}
	if s.Kind() == types.FieldVal {
		value, _ := f.field(f.operand(e.X), f.t(e.X), f.path(s, e))
		return value
	}
	return f.method(e, f.sigOf(e))
}

// method makes a function value of signature SIG for the method that E names.
func (f *fn) method(e *ast.SelectorExpr, sig *types.Signature) string {
	s := f.info.Selections[e]
	params, args := f.g.params(sig)
	name := f.next("method")
	inner := &fn{g: f.g, info: f.info, with: f.with, sig: sig, names: map[types.Object]string{}}
	body := ""
	var fields, stores []string
	env := f.next("env")
	if s.Kind() == types.MethodExpr {
		recv := subst(s.Recv(), f.with)
		chosen := f.lookup(recv, s.Obj().(*types.Func), e.Pos())
		if !f.g.canRecover(chosen.Obj().(*types.Func)) {
			inner.line("go_called = 0;")
		}
		body = inner.callMethod(e.Pos(), args[0], recv, chosen, f.chosenTypes(e.Sel, chosen), args[1:])
	} else {
		// The receiver is evaluated now, not when the value is called.
		recv := f.t(e.X)
		chosen := f.lookupOn(recv, s.Obj().(*types.Func), e.Pos())
		with := f.chosenTypes(e.Sel, chosen)
		path, method := chosen.Index(), chosen.Obj().(*types.Func)
		base := ""
		if !isInterface(recv) && pointee(recv) == nil {
			base = f.place(e.X)
		} else {
			base = f.operand(e.X)
		}
		value, at := f.field(base, recv, path[:len(path)-1])
		switch wants := !isInterface(at) && pointee(method.Signature().Recv().Type()) != nil; {
		case isInterface(at):
			value = f.tmp(at, value)
			f.line("GO_CHECK(%s.t);", value)
		case wants && pointee(at) == nil:
			value, at = "&"+value, types.NewPointer(at)
		case !wants && pointee(at) != nil:
			value = f.tmp(at, value)
			f.line("GO_CHECK(%s);", value)
			value, at = "*"+value, pointee(at)
		}
		fields, stores = []string{f.g.c(at) + " a0;"}, []string{fmt.Sprintf("%s->a0 = %s;", env, value)}
		if !f.g.canRecover(method) {
			inner.line("go_called = 0;")
		}
		body = inner.callMethod(e.Pos(), "env->a0", at, f.lookupOn(at, method, e.Pos()), with, args)
	}
	if sig.Results().Len() > 0 {
		body = "return " + body
	}
	inner.line("%s;", body)
	f.closure(name, env, fields, stores, f.g.result(sig), params, inner.text())
	return "(&" + env + "->head)"
}

// path is the field path of S, looked up again when type parameters differ.
func (f *fn) path(s *types.Selection, e *ast.SelectorExpr) []int {
	if len(f.with) == 0 {
		return s.Index()
	}
	_, index, _ := types.LookupFieldOrMethod(f.t(e.X), true, s.Obj().Pkg(), s.Obj().Name())
	if index == nil {
		return s.Index()
	}
	return index
}

// lookup finds METHOD in the method set of T.
func (f *fn) lookup(t types.Type, method *types.Func, pos token.Pos) *types.Selection {
	chosen := types.NewMethodSet(t).Lookup(method.Pkg(), method.Name())
	if chosen == nil {
		unsupported(pos, "%s has no method %s", t, method.Name())
	}
	return chosen
}

func (f *fn) lookupOn(t types.Type, method *types.Func, pos token.Pos) *types.Selection {
	if pointee(t) == nil && !isInterface(t) {
		if chosen := types.NewMethodSet(t).Lookup(method.Pkg(), method.Name()); chosen != nil {
			return chosen
		}
		return f.lookup(types.NewPointer(t), method, pos)
	}
	return f.lookup(t, method, pos)
}

// operand is like expr but keeps an addressable operand in place.
func (f *fn) operand(e ast.Expr) string {
	switch x := ast.Unparen(e).(type) {
	case *ast.Ident:
		return f.ident(x)
	case *ast.CallExpr, *ast.TypeAssertExpr, *ast.CompositeLit:
		return f.tmp(f.t(e), f.expr(e))
	}
	return f.expr(e)
}

func (f *fn) deref(t types.Type, p string) string {
	if f.g.c(t) == "void *" {
		return "(*((" + f.g.c(pointee(t)) + " *)" + p + "))"
	}
	return "(*" + p + ")"
}

// place returns an assignable C expression for E.
func (f *fn) place(e ast.Expr) string {
	switch x := ast.Unparen(e).(type) {
	case *ast.StarExpr:
		p := f.expr(x.X)
		if !fixed(p) {
			p = f.tmp(f.t(x.X), p)
		}
		f.line("GO_CHECK(%s);", p)
		return f.deref(f.t(x.X), p)
	case *ast.CompositeLit:
		return f.tmp(f.t(x), f.expr(x))
	}
	return f.expr(e)
}

func simple(value string) bool {
	for _, c := range value {
		if !(c == '_' || c >= '0' && c <= '9' || c >= 'a' && c <= 'z' || c >= 'A' && c <= 'Z') {
			return false
		}
	}
	return true
}

// element reads what a map holds for a key, or zero.
func (f *fn) element(m *mapTarget, t types.Type) string {
	found, value := f.next("found"), f.tmp(t, f.g.zero(t))
	f.line("%s *%s = %s;", f.g.c(t), found, m.find())
	f.line("if (%s) %s = *%s;", found, value, found)
	return value
}

func (f *fn) index(e *ast.IndexExpr) string {
	if tv := f.info.Types[e.X]; tv.IsType() || !tv.IsValue() {
		return f.function(e)
	}
	t := f.t(e.X)
	if _, ok := under(t).(*types.Signature); ok {
		return f.function(e)
	}
	if u, ok := under(t).(*types.Map); ok {
		m := f.mapIndex(e, true)
		return f.element(m, u.Elem())
	}
	base := f.operand(e.X)
	if _, isSlice := under(t).(*types.Slice); (isSlice || isString(t)) && !simple(base) {
		base = f.tmp(t, base)
	}
	mark := len(f.out)
	i := f.expr(e.Index)
	if len(f.out) > mark && simple(base) && !strings.HasPrefix(base, "t_") {
		if _, isArray := under(t).(*types.Array); !isArray {
			f.hold2(mark, &base, t)
		}
	}
	if !simple(i) && f.info.Types[e.Index].Value == nil {
		i = f.tmp(types.Default(f.t(e.Index)), i)
	}
	count, items := "", ""
	switch u := under(t).(type) {
	case *types.Basic:
		count, items = base+".n", base+".p"
	case *types.Slice:
		count, items = base+".n", base+".p"
	case *types.Array:
		count, items = fmt.Sprint(u.Len()), base+".v"
	case *types.Pointer:
		if !simple(base) {
			base = f.tmp(t, base)
		}
		count, items = fmt.Sprint(under(u.Elem()).(*types.Array).Len()), base+"->v"
		f.line("GO_CHECK(%s);", base)
	}
	if !(f.info.Types[e.Index].Value != nil && count[0] >= '0' && count[0] <= '9') {
		f.line("GO_BOUND(%s, %s);", i, count)
	}
	return items + "[" + i + "]"
}

func (f *fn) hold2(at int, value *string, t types.Type) {
	list := []string{*value}
	f.hold(at, list, func(int) types.Type { return t })
	*value = list[0]
}

func (f *fn) slice(e *ast.SliceExpr) string {
	t := f.t(e.X)
	low, high, limit := "0", "-1", "-1"
	base := ""
	array, isArray := under(t).(*types.Array)
	if p := pointee(t); p != nil {
		array, isArray = under(p).(*types.Array)
		base = f.tmp(t, f.expr(e.X))
		f.line("GO_CHECK(%s);", base)
	} else if isArray {
		base = f.tmp(types.NewPointer(t), "&"+f.place(e.X))
	} else {
		base = f.tmp(t, f.expr(e.X))
	}
	bound := func(x ast.Expr, to *string) {
		if x != nil {
			*to = f.tmp(types.Typ[types.Int], "(int64_t)"+paren(f.expr(x)))
		}
	}
	bound(e.Low, &low)
	bound(e.High, &high)
	bound(e.Max, &limit)
	if isString(t) {
		return f.tmp(t, fmt.Sprintf("go_slice_text(%s, %s, %s)", base, low, orLength(e.High, high, base+".n")))
	}
	result := f.t(e)
	c := f.g.c(result)
	length, size, items := base+".n", base+".c", base+".p"
	if isArray {
		length = fmt.Sprint(array.Len())
		size, items = length, base+"->v"
	}
	high, limit = orLength(e.High, high, length), orLength(e.Max, limit, size)
	f.line("GO_SLICE(%s, %s, %s, %s);", low, high, limit, size)
	return f.tmp(result, fmt.Sprintf("(%s){%s + (%s == %s ? 0 : %s), %s - %s, %s - %s}", c, items, limit, low, low, high, low, limit, low))
}

func orLength(e ast.Expr, value, length string) string {
	if e == nil {
		return length
	}
	return value
}

func paren(s string) string {
	if simple(s) {
		return s
	}
	return "(" + s + ")"
}

func (f *fn) unary(e *ast.UnaryExpr) string {
	t := f.t(e)
	switch e.Op {
	case token.AND:
		if literal, ok := ast.Unparen(e.X).(*ast.CompositeLit); ok {
			return f.addressOf(f.expr(literal), f.t(literal))
		}
		return "(&" + f.place(e.X) + ")"
	case token.ARROW:
		c := f.t(e.X)
		elem := under(c).(*types.Chan).Elem()
		from := f.tmp(c, f.expr(e.X))
		value := f.tmp(elem, f.g.zero(elem))
		f.line("go_receive(%s, &%s);", from, value)
		return value
	case token.NOT:
		return "(!" + f.expr(e.X) + ")"
	case token.ADD:
		return f.expr(e.X)
	case token.SUB:
		if basicInfo(t)&types.IsComplex != 0 {
			v := f.tmp(t, f.expr(e.X))
			return fmt.Sprintf("(%s){-%s.re, -%s.im}", f.g.c(t), v, v)
		}
		return fmt.Sprintf("((%s)-%s)", f.g.c(t), paren(f.expr(e.X)))
	case token.XOR:
		return fmt.Sprintf("((%s)~%s)", f.g.c(t), paren(f.expr(e.X)))
	}
	unsupported(e.Pos(), "operator %s is not supported yet", e.Op)
	return ""
}

// A lookup or comparison can read the bytes directly. A map insertion
// or a string stored for later use must retain its own copy.
func (f *fn) textOperand(e ast.Expr, borrow bool) string {
	if borrow {
		c, ok := ast.Unparen(e).(*ast.CallExpr)
		if ok && len(c.Args) == 1 && f.info.Types[c.Fun].IsType() && isString(f.t(c)) && isBytes(f.t(c.Args[0]), types.Uint8) {
			b := f.tmp(f.t(c.Args[0]), f.expr(c.Args[0]))
			return fmt.Sprintf("GO_TEXT(%s.p, %s.n)", b, b)
		}
	}
	return f.expr(e)
}

func (f *fn) binaryExpr(e *ast.BinaryExpr) string {
	if e.Op == token.LAND || e.Op == token.LOR {
		left := f.expr(e.X)
		lines, right := f.capture(func() string { return f.expr(e.Y) })
		if len(lines) == 0 {
			return fmt.Sprintf("(%s %s %s)", left, e.Op, right)
		}
		value := f.next("t")
		f.line("bool %s = %s;", value, left)
		if e.Op == token.LAND {
			f.line("if (%s) {", value)
		} else {
			f.line("if (!%s) {", value)
		}
		f.out = append(f.out, lines...)
		f.line("%s = %s;", value, right)
		f.line("}")
		return value
	}
	x, y := f.t(e.X), f.t(e.Y)
	compareText := e.Op != token.ADD && isString(x) && isString(y)
	// Like Go, compare the contents after evaluating both operands, even
	// when the second operand calls code that changes the backing array.
	left := f.textOperand(e.X, compareText)
	mark := len(f.out)
	right := f.textOperand(e.Y, compareText)
	if len(f.out) > mark && f.info.Types[e.X].Value == nil {
		f.hold2(mark, &left, x)
	}
	switch e.Op {
	case token.EQL:
		return f.equal(e.Pos(), left, right, x, y)
	case token.NEQ:
		return "(!" + f.equal(e.Pos(), left, right, x, y) + ")"
	}
	kind := f.t(e)
	if e.Op == token.LSS || e.Op == token.LEQ || e.Op == token.GTR || e.Op == token.GEQ {
		if isString(x) {
			return fmt.Sprintf("(go_compare(%s, %s) %s 0)", left, right, e.Op)
		}
		return fmt.Sprintf("(%s %s %s)", left, e.Op, right)
	}
	return f.binary(e.Pos(), e.Op, left, right, kind, y, e.Y)
}

func (f *fn) binary(pos token.Pos, op token.Token, left, right string, t, rightType types.Type, rightExpr ast.Expr) string {
	c := f.g.c(t)
	info := basicInfo(t)
	switch {
	case info&types.IsComplex != 0:
		a, b := f.tmp(t, left), f.tmp(t, right)
		if op == token.ADD || op == token.SUB {
			return f.tmp(t, fmt.Sprintf("(%s){%s.re %s %s.re, %s.im %s %s.im}", c, a, op, b, a, op, b))
		}
		name := map[token.Token]string{token.MUL: "go_complex_mul", token.QUO: "go_complex_div"}[op]
		value := f.held("GoComplex", fmt.Sprintf("%s((GoComplex){%s.re, %s.im}, (GoComplex){%s.re, %s.im})", name, a, a, b, b))
		return f.tmp(t, fmt.Sprintf("(%s){%s.re, %s.im}", c, value, value))
	case op == token.ADD && info&types.IsString != 0:
		return f.tmp(t, fmt.Sprintf("go_concat(%s, %s)", left, right))
	case op == token.SHL || op == token.SHR:
		bits := map[string]int{"int8_t": 8, "uint8_t": 8, "int16_t": 16, "uint16_t": 16, "int32_t": 32, "uint32_t": 32}[c]
		if bits == 0 {
			bits = 64
		}
		if v := f.info.Types[rightExpr].Value; v != nil {
			n, _ := constant.Uint64Val(constant.ToInt(v))
			if n >= uint64(bits) {
				if op == token.SHR && info&types.IsUnsigned == 0 {
					return fmt.Sprintf("((%s)(%s >> %d))", c, left, bits-1)
				}
				return "((" + c + ")0)"
			}
			return fmt.Sprintf("((%s)(%s %s %d))", c, left, op, n)
		}
		if !simple(right) {
			right = f.tmp(types.Default(rightType), right)
		}
		if basicInfo(rightType)&types.IsUnsigned == 0 {
			f.line("if (%s < 0) go_panic_text(\"runtime error: negative shift amount\");", right)
		}
		over := "0"
		if op == token.SHR && info&types.IsUnsigned == 0 {
			over = fmt.Sprintf("%s >> %d", left, bits-1)
		}
		return fmt.Sprintf("((%s)((uint64_t)%s < %d ? %s %s (int)%s : %s))", c, right, bits, left, op, right, over)
	case (op == token.QUO || op == token.REM) && info&types.IsInteger != 0:
		if v := f.info.Types[rightExpr].Value; v != nil {
			if constant.Sign(v) < 0 && constant.Compare(v, token.EQL, constant.MakeInt64(-1)) {
				if op == token.REM {
					return "((" + c + ")0)"
				}
				return fmt.Sprintf("((%s)(0 - %s))", c, left)
			}
			return fmt.Sprintf("((%s)(%s %s %s))", c, left, op, right)
		}
		if !simple(right) {
			right = f.tmp(t, right)
		}
		f.line("if (%s == 0) go_panic_text(\"runtime error: integer divide by zero\");", right)
		if info&types.IsUnsigned == 0 {
			if op == token.REM {
				return fmt.Sprintf("((%s)(%s == -1 ? 0 : %s %% %s))", c, right, left, right)
			}
			return fmt.Sprintf("((%s)(%s == -1 ? 0 - %s : %s / %s))", c, right, left, left, right)
		}
		return fmt.Sprintf("((%s)(%s %s %s))", c, left, op, right)
	case op == token.AND_NOT:
		return fmt.Sprintf("((%s)(%s & ~%s))", c, left, paren(right))
	}
	return fmt.Sprintf("((%s)(%s %s %s))", c, left, op, right)
}

func isNil(t types.Type) bool {
	b, ok := t.(*types.Basic)
	return ok && b.Kind() == types.UntypedNil
}

func (f *fn) equal(pos token.Pos, left, right string, x, y types.Type) string {
	if isNil(x) {
		left, right, x, y = right, left, y, x
	}
	if isNil(y) {
		switch under(x).(type) {
		case *types.Slice:
			return "(" + paren(left) + ".p == 0)"
		case *types.Interface:
			return "(" + paren(left) + ".t == 0)"
		}
		return "(" + left + " == 0)"
	}
	if isInterface(x) != isInterface(y) {
		if isInterface(x) {
			right, y = f.convert(right, y, x), x
		} else {
			left, x = f.convert(left, x, y), y
		}
	}
	switch under(x).(type) {
	case *types.Interface:
		return fmt.Sprintf("go_same_any(%s, %s)", left, right)
	case *types.Struct, *types.Array:
		a, b := f.tmp(x, left), f.tmp(y, right)
		return fmt.Sprintf("go_equal(%s, &%s, &%s)", f.g.descriptor(x), a, b)
	}
	if basicInfo(x)&types.IsComplex != 0 {
		a, b := f.tmp(x, left), f.tmp(y, right)
		return fmt.Sprintf("(%s.re == %s.re && %s.im == %s.im)", a, b, a, b)
	}
	if isString(x) {
		return fmt.Sprintf("go_same_text(%s, %s)", left, right)
	}
	return fmt.Sprintf("(%s == %s)", left, right)
}

// holds tests the dynamic type of an interface VALUE.
func (f *fn) holds(value string, to types.Type) string {
	if isNil(to) {
		return "(" + value + ".t == 0)"
	}
	if u, ok := under(to).(*types.Interface); ok {
		if u.NumMethods() == 0 {
			return "(" + value + ".t != 0)"
		}
		return fmt.Sprintf("go_implements(%s.t, %s)", value, f.g.descriptor(to))
	}
	return fmt.Sprintf("(%s.t == %s)", value, f.g.descriptor(to))
}

func (f *fn) unbox(value string, t types.Type) string {
	if pointee(t) != nil {
		return fmt.Sprintf("((%s)%s.data)", f.g.c(t), value)
	}
	return fmt.Sprintf("(*(%s *)%s.data)", f.g.c(t), value)
}

// convert makes VALUE assignable from type FROM to type TO.
func (f *fn) convert(value string, from, to types.Type) string {
	if isNil(from) {
		return f.g.zero(to)
	}
	if isInterface(to) && !isInterface(from) {
		from = types.Default(from)
		d := f.g.box(from)
		if pointee(from) != nil {
			return fmt.Sprintf("((GoAny){%s, (void *)%s})", d, paren(value))
		}
		box := f.next("p")
		f.line("%s *%s = %s;", f.g.c(from), box, f.g.allocate(from, ""))
		f.line("*%s = %s;", box, value)
		return fmt.Sprintf("((GoAny){%s, %s})", d, box)
	}
	return f.recast(value, from, to)
}

// recast changes between distinct C names of identically laid out types.
func (f *fn) recast(value string, from, to types.Type) string {
	a, b := f.g.c(from), f.g.c(to)
	if a == b {
		return value
	}
	if scalar(to) {
		return "((" + b + ")" + paren(value) + ")"
	}
	held := f.tmp(from, value)
	if _, ok := under(to).(*types.Slice); ok {
		return slice(b, held)
	}
	return fmt.Sprintf("(*(%s *)&%s)", b, held)
}
