package main

import (
	"fmt"
	"go/ast"
	"go/constant"
	"go/token"
	"go/types"
	"sort"
	"strings"
)

func (f *fn) block(list []ast.Stmt) {
	for _, s := range list {
		f.stmt(s)
	}
}

func (f *fn) braces(list []ast.Stmt) {
	f.line("{")
	f.block(list)
	f.line("}")
}

func (f *fn) stmt(s ast.Stmt) {
	label := f.label
	f.label = ""
	switch s := s.(type) {
	case *ast.EmptyStmt:
	case *ast.BlockStmt:
		f.braces(s.List)
	case *ast.ExprStmt:
		if value := f.discard(s.X); value != "" {
			f.line("%s;", value)
		}
	case *ast.AssignStmt:
		f.assign(s)
	case *ast.IncDecStmt:
		t := f.t(s.X)
		if m := f.mapIndex(s.X, false); m != nil {
			place := f.putMap(m)
			if basicInfo(t)&types.IsComplex != 0 {
				f.line("%s.re%s;", place, s.Tok)
			} else {
				f.line("%s%s;", place, s.Tok)
			}
			return
		}
		if basicInfo(t)&types.IsComplex != 0 {
			f.line("%s.re%s;", f.place(s.X), s.Tok)
			return
		}
		f.line("%s%s;", f.place(s.X), s.Tok)
	case *ast.DeclStmt:
		for _, spec := range s.Decl.(*ast.GenDecl).Specs {
			if v, ok := spec.(*ast.ValueSpec); ok && s.Decl.(*ast.GenDecl).Tok == token.VAR {
				f.declare(v)
			}
		}
	case *ast.ReturnStmt:
		f.returns(s)
	case *ast.IfStmt:
		f.line("{")
		if s.Init != nil {
			f.stmt(s.Init)
		}
		// Do not lower platform-specific calls in a branch Go proves dead.
		// The initializer still runs, and its declarations stay block-scoped.
		if v := f.info.Types[s.Cond].Value; v != nil && v.Kind() == constant.Bool {
			if constant.BoolVal(v) {
				f.braces(s.Body.List)
			} else if s.Else != nil {
				f.stmt(s.Else)
			}
			f.line("}")
			return
		}
		f.line("if (%s) {", f.expr(s.Cond))
		f.block(s.Body.List)
		if s.Else != nil {
			f.line("} else {")
			f.stmt(s.Else)
		}
		f.line("}")
		f.line("}")
	case *ast.ForStmt:
		f.loop(s, label)
	case *ast.RangeStmt:
		f.ranges(s, label)
	case *ast.SwitchStmt:
		f.switches(s, label)
	case *ast.TypeSwitchStmt:
		f.typeSwitch(s, label)
	case *ast.LabeledStmt:
		f.names[f.info.Defs[s.Label]] = "label"
		f.line("label_%s:;", mangle(s.Label.Name))
		f.label = s.Label.Name
		f.stmt(s.Stmt)
	case *ast.BranchStmt:
		f.branch(s)
	case *ast.DeferStmt:
		once := f.over == nil && !f.again
		for _, at := range f.scopes {
			once = once && !at.loop
		}
		closure := f.later(s.Call, once, true)
		record := "go_new(sizeof(GoDeferred))"
		if once {
			name := f.next("record")
			f.hoisted = append(f.hoisted, fmt.Sprintf("GoDeferred %s;", name))
			record = "&" + name
		}
		f.line("go_defer(%s, %s, %s, %t);", f.frame, record, closure, f.recovers(s.Call))
	case *ast.GoStmt:
		f.line("go_start(%s);", f.later(s.Call, false, false))
	case *ast.SendStmt:
		elem := under(f.t(s.Chan)).(*types.Chan).Elem()
		c := f.tmp(f.t(s.Chan), f.expr(s.Chan))
		f.line("go_send(%s, &%s);", c, f.tmp(elem, f.convert(f.expr(s.Value), f.t(s.Value), elem)))
	case *ast.SelectStmt:
		f.selects(s, label)
	default:
		unsupported(s.Pos(), "%T is not supported yet", s)
	}
}

func (f *fn) declare(v *ast.ValueSpec) {
	if len(v.Values) == 1 && len(v.Names) > 1 {
		results := f.t(v.Values[0]).(*types.Tuple)
		values := f.many(v.Values[0], len(v.Names))
		for i, name := range v.Names {
			if object := f.info.Defs[name]; object != nil && name.Name != "_" {
				f.local(object, f.convert(values[i], results.At(i).Type(), subst(object.Type(), f.with)))
			}
		}
		return
	}
	var values []string
	for i, name := range v.Names {
		if i < len(v.Values) {
			value := f.expr(v.Values[i])
			if object := f.info.Defs[name]; object != nil {
				value = f.convert(value, f.t(v.Values[i]), subst(object.Type(), f.with))
				if len(v.Names) > 1 {
					value = f.tmp(subst(object.Type(), f.with), value)
				}
			}
			values = append(values, value)
		}
	}
	for i, name := range v.Names {
		object := f.info.Defs[name]
		if name.Name == "_" || object == nil {
			if i < len(values) {
				f.line("(void)%s;", values[i])
			}
			continue
		}
		if i < len(values) {
			f.local(object, values[i])
		} else {
			f.local(object, "")
		}
	}
}

// store writes VALUE, whose type is FROM, to the target E.
func (f *fn) store(e ast.Expr, value string, from types.Type, define bool) {
	name, ok := ast.Unparen(e).(*ast.Ident)
	if ok && name.Name == "_" {
		f.line("(void)%s;", value)
		return
	}
	if ok && define {
		if object := f.info.Defs[name]; object != nil {
			f.local(object, f.convert(value, from, subst(object.Type(), f.with)))
			return
		}
	}
	value = f.convert(value, from, f.t(e))
	if m := f.mapIndex(e, false); m != nil {
		f.storeMap(m, value)
		return
	}
	f.line("%s = %s;", f.place(e), value)
}

type mapTarget struct {
	m, key string
	t      *types.Map
}

// find is a call for the place of the value, or zero.
func (m *mapTarget) find() string { return m.access(false) }

func (m *mapTarget) access(put bool) string {
	if key, ok := under(m.t.Key()).(*types.Basic); ok {
		switch key.Kind() {
		case types.String:
			if !put {
				return fmt.Sprintf("go_map_find_text(%s, %s)", m.m, m.key)
			}
		case types.Int, types.Int64, types.Uint, types.Uint64:
			return fmt.Sprintf("go_map_int(%s, (uint64_t)%s, %t)", m.m, m.key, put)
		}
	}
	if put {
		return fmt.Sprintf("go_map_put(%s, &%s)", m.m, m.key)
	}
	return fmt.Sprintf("go_map_find(%s, &%s)", m.m, m.key)
}

func (f *fn) mapIndex(e ast.Expr, readOnly bool) *mapTarget {
	x, ok := ast.Unparen(e).(*ast.IndexExpr)
	if !ok {
		return nil
	}
	t, ok := under(f.t(x.X)).(*types.Map)
	if !ok {
		return nil
	}
	m := f.tmp(f.t(x.X), f.expr(x.X))
	key := f.textOperand(x.Index, readOnly && isString(t.Key()))
	return &mapTarget{m, f.tmp(t.Key(), f.convert(key, f.t(x.Index), t.Key())), t}
}

func (f *fn) storeMap(m *mapTarget, value string) {
	held := f.tmp(m.t.Elem(), value)
	f.line("*(%s *)%s = %s;", f.g.c(m.t.Elem()), m.access(true), held)
}

// fails has the operators that can panic. They must not leave a new entry in a map.
var fails = map[token.Token]bool{token.QUO: true, token.REM: true, token.SHL: true, token.SHR: true}

// putMap finds or adds the entry and returns its value as a place to store.
func (f *fn) putMap(m *mapTarget) string {
	c := f.g.c(m.t.Elem())
	at := f.next("t")
	f.line("%s *%s = (%s *)%s;", c, at, c, m.access(true))
	return "(*" + at + ")"
}

func (f *fn) assign(s *ast.AssignStmt) {
	if s.Tok != token.ASSIGN && s.Tok != token.DEFINE {
		op := assignOps[s.Tok]
		t := f.t(s.Lhs[0])
		if m := f.mapIndex(s.Lhs[0], false); m != nil {
			if !fails[op] {
				right := f.expr(s.Rhs[0])
				if f.info.Types[s.Rhs[0]].Value == nil {
					right = f.tmp(f.t(s.Rhs[0]), right)
				}
				place := f.putMap(m)
				f.line("%s = %s;", place, f.binary(s.Pos(), op, place, right, t, f.t(s.Rhs[0]), s.Rhs[0]))
				return
			}
			old := f.element(m, t)
			f.storeMap(m, f.binary(s.Pos(), op, old, f.expr(s.Rhs[0]), t, f.t(s.Rhs[0]), s.Rhs[0]))
			return
		}
		right := f.expr(s.Rhs[0])
		place := f.place(s.Lhs[0])
		f.line("%s = %s;", place, f.binary(s.Pos(), op, place, right, t, f.t(s.Rhs[0]), s.Rhs[0]))
		return
	}
	define := s.Tok == token.DEFINE
	if len(s.Lhs) == len(s.Rhs) {
		if len(s.Lhs) == 1 {
			if !define && runs(s.Lhs[0]) {
				if set := f.target(s.Lhs[0]); set != nil {
					set(f.convert(f.expr(s.Rhs[0]), f.t(s.Rhs[0]), f.t(s.Lhs[0])))
					return
				}
			}
			f.store(s.Lhs[0], f.expr(s.Rhs[0]), f.t(s.Rhs[0]), define)
			return
		}
		// Operands of index and pointer targets are read before any store.
		targets := make([]func(string), len(s.Lhs))
		if !define {
			for i, e := range s.Lhs {
				targets[i] = f.target(e)
			}
		}
		values := make([]string, len(s.Rhs))
		for i, e := range s.Rhs {
			to := f.t(e)
			if name, ok := s.Lhs[i].(*ast.Ident); !ok || name.Name != "_" {
				to = f.t(s.Lhs[i])
				if ok && define && f.info.Defs[name] != nil {
					to = subst(f.info.Defs[name].Type(), f.with)
				}
			} else if b, ok := to.(*types.Basic); ok && b.Kind() == types.UntypedNil {
				continue
			}
			values[i] = f.tmp(to, f.convert(f.expr(e), f.t(e), to))
		}
		for i, e := range s.Lhs {
			if values[i] == "" {
				continue
			}
			if targets[i] != nil {
				targets[i](values[i])
				continue
			}
			to := f.t(s.Rhs[i])
			if name, ok := e.(*ast.Ident); !ok || name.Name != "_" {
				to = f.t(e)
			}
			f.store(e, values[i], to, define)
		}
		return
	}
	targets := make([]func(string), len(s.Lhs))
	if !define {
		for i, e := range s.Lhs {
			targets[i] = f.target(e)
		}
	}
	values := f.many(s.Rhs[0], len(s.Lhs))
	results := f.manyTypes(s.Rhs[0], len(s.Lhs))
	for i, e := range s.Lhs {
		if targets[i] != nil {
			targets[i](f.convert(values[i], results[i], f.t(e)))
		} else {
			f.store(e, values[i], results[i], define)
		}
	}
}

// target evaluates the operands of the assignment target E and returns the
// store. Checks belong to the store, which happens later. A plain variable has
// no operands and gives nil.
func (f *fn) target(e ast.Expr) func(string) {
	if _, ok := ast.Unparen(e).(*ast.Ident); ok {
		return nil
	}
	if m := f.mapIndex(e, false); m != nil {
		return func(v string) { f.storeMap(m, v) }
	}
	place := f.lazy(e)
	return func(v string) { f.line("%s = %s;", place(), v) }
}

func (f *fn) lazy(e ast.Expr) func() string {
	checked := func(p string) func() string {
		return func() string {
			f.line("GO_CHECK(%s);", p)
			return "(*" + p + ")"
		}
	}
	switch x := ast.Unparen(e).(type) {
	case *ast.StarExpr:
		t := f.t(x.X)
		p := f.tmp(t, f.expr(x.X))
		return func() string {
			f.line("GO_CHECK(%s);", p)
			return f.deref(t, p)
		}
	case *ast.SelectorExpr:
		if s := f.info.Selections[x]; s != nil {
			base, t := func() string { return "" }, f.t(x.X)
			if pointee(t) != nil {
				p := f.tmp(t, f.expr(x.X))
				base = func() string { return p }
			} else {
				base = f.lazy(x.X)
			}
			return func() string {
				value, _ := f.field(base(), t, f.path(s, x))
				return value
			}
		}
	case *ast.IndexExpr:
		t := f.t(x.X)
		var base func() string
		count := ""
		switch u := under(t).(type) {
		case *types.Slice:
			s := f.tmp(t, f.expr(x.X))
			base, count = func() string { return s + ".p" }, s+".n"
		case *types.Array:
			inner := f.lazy(x.X)
			base, count = func() string { return inner() + ".v" }, fmt.Sprint(u.Len())
		case *types.Pointer:
			p := checked(f.tmp(t, f.expr(x.X)))
			base, count = func() string { return p() + ".v" }, fmt.Sprint(under(u.Elem()).(*types.Array).Len())
		default:
			return func() string { return f.place(e) }
		}
		i := f.tmp(types.Default(f.t(x.Index)), f.expr(x.Index))
		return func() string {
			f.line("GO_BOUND(%s, %s);", i, count)
			return base() + "[" + i + "]"
		}
	}
	return func() string { return f.place(e) }
}

var assignOps = map[token.Token]token.Token{
	token.ADD_ASSIGN: token.ADD, token.SUB_ASSIGN: token.SUB, token.MUL_ASSIGN: token.MUL,
	token.QUO_ASSIGN: token.QUO, token.REM_ASSIGN: token.REM, token.AND_ASSIGN: token.AND,
	token.OR_ASSIGN: token.OR, token.XOR_ASSIGN: token.XOR, token.SHL_ASSIGN: token.SHL,
	token.SHR_ASSIGN: token.SHR, token.AND_NOT_ASSIGN: token.AND_NOT,
}

func (f *fn) returns(s *ast.ReturnStmt) {
	results := subst(f.sig.Results(), f.with).(*types.Tuple)
	var values []string
	switch {
	case len(s.Results) == 0 && f.named:
		values = f.results
	case len(s.Results) == 1 && results.Len() > 1:
		values = f.many(s.Results[0], results.Len())
		from := f.t(s.Results[0]).(*types.Tuple)
		for i := range values {
			values[i] = f.convert(values[i], from.At(i).Type(), results.At(i).Type())
		}
	default:
		for i, e := range s.Results {
			before := len(f.out)
			value := f.convert(f.expr(e), f.t(e), results.At(i).Type())
			if len(f.out) > before {
				f.hold(before, values, func(i int) types.Type { return results.At(i).Type() })
			}
			values = append(values, value)
		}
	}
	f.finish(values, len(s.Results) == 0 && f.named)
}

// finish leaves the function with its converted results.
func (f *fn) finish(values []string, bare bool) {
	results := subst(f.sig.Results(), f.with).(*types.Tuple)
	if f.over != nil {
		if bare {
			f.over.bare = true
			f.line("*env->exit = 2;")
		} else {
			f.over.ret = true
			for i, value := range values {
				f.line("env->ret->r%d = %s;", i, value)
			}
			f.line("*env->exit = 1;")
		}
		f.line("return 0;")
		return
	}
	if !f.deferred {
		if f.named && !bare {
			// A closure that uses the results sees what is returned.
			var stores []string
			for i := range results.Len() {
				if f.boxed[f.sig.Results().At(i)] {
					stores = append(stores, f.results[i])
				} else {
					stores = append(stores, "")
				}
			}
			if strings.Join(stores, "") != "" {
				for i := range values {
					values[i] = f.tmp(results.At(i).Type(), values[i])
				}
				for i, to := range stores {
					if to != "" {
						f.line("%s = %s;", to, values[i])
					}
				}
			}
		}
		f.returnResults(values, results)
		return
	}
	if !bare {
		for i := range values {
			if len(values) > 1 {
				values[i] = f.tmp(results.At(i).Type(), values[i])
			}
		}
		for i := range values {
			f.line("%s = %s;", f.results[i], values[i])
		}
	}
	f.line("goto done;")
}

// hold moves earlier operands into variables declared before line AT, because
// a later operand ran statements that may change what they read.
func (f *fn) hold(at int, values []string, kind func(int) types.Type) {
	var lines []string
	for i, value := range values {
		if fixed(value) {
			continue
		}
		name := f.next("t")
		lines = append(lines, fmt.Sprintf("%s %s = %s;", f.g.c(kind(i)), name, value))
		values[i] = name
	}
	if len(lines) > 0 {
		f.out = append(f.out[:at:at], append(lines, f.out[at:]...)...)
	}
}

// fixed reports whether a C operand reads nothing that can change.
func fixed(value string) bool {
	if value == "" || strings.HasPrefix(value, "t_") && !strings.ContainsAny(value, " .[(-") {
		return true
	}
	return value[0] >= '0' && value[0] <= '9' && !strings.ContainsAny(value, " ")
}

func (f *fn) enter(label string, loop bool) *scope {
	s := &scope{label: label, loop: loop, breakTo: f.next("brk"), continueTo: f.next("next")}
	f.scopes = append(f.scopes, s)
	return s
}

func (f *fn) leave(s *scope) {
	f.scopes = f.scopes[:len(f.scopes)-1]
	if s.breakUsed {
		f.line("%s:;", s.breakTo)
	}
}

func (f *fn) branch(s *ast.BranchStmt) {
	switch s.Tok {
	case token.GOTO:
		if f.over != nil && f.names[f.info.Uses[s.Label]] == "" {
			f.exit(s)
			return
		}
		f.line("goto label_%s;", mangle(s.Label.Name))
	case token.FALLTHROUGH:
		f.line("goto %s;", f.scopes[len(f.scopes)-1].continueTo)
		f.scopes[len(f.scopes)-1].nextUsed = true
	default:
		for i := len(f.scopes) - 1; i >= 0; i-- {
			at := f.scopes[i]
			if s.Label != nil && at.label != s.Label.Name || s.Label == nil && s.Tok == token.CONTINUE && !at.loop {
				continue
			}
			if at.body {
				if s.Tok == token.BREAK {
					f.line("return 0;")
				} else {
					f.line("return 1;")
				}
				return
			}
			innermost := i == len(f.scopes)-1 && at.loop
			if s.Tok == token.BREAK {
				if innermost {
					f.line("break;")
				} else {
					at.breakUsed = true
					f.line("goto %s;", at.breakTo)
				}
			} else if innermost && at.natural {
				f.line("continue;")
			} else {
				at.nextUsed = true
				f.line("goto %s;", at.continueTo)
			}
			return
		}
		if f.over == nil {
			unsupported(s.Pos(), "%s outside a loop", s.Tok)
		}
		f.exit(s)
	}
}

func (f *fn) loop(s *ast.ForStmt, label string) {
	f.line("{")
	var own []types.Object
	if s.Init != nil {
		f.stmt(s.Init)
		if a, ok := s.Init.(*ast.AssignStmt); ok && a.Tok == token.DEFINE {
			for _, e := range a.Lhs {
				if object := f.info.Defs[e.(*ast.Ident)]; object != nil && f.boxed[object] {
					own = append(own, object)
				}
			}
		}
	}
	at := f.enter(label, true)
	condition, test := "", []string(nil)
	if s.Cond != nil {
		test = f.apart(func() { condition = f.expr(s.Cond) })
	}
	var post []string
	step := func() {
		if s.Post != nil {
			f.stmt(s.Post)
		}
	}
	if len(own) == 0 {
		post = f.apart(step)
	}
	if len(own) == 0 && len(post) <= 1 {
		at.natural = true
		third := strings.TrimSuffix(strings.Join(post, ""), ";")
		if len(test) == 0 {
			f.line("for (; %s; %s) {", condition, third)
		} else {
			f.line("for (;; %s) {", third)
			f.out = append(f.out, test...)
			f.line("if (!(%s)) break;", condition)
		}
		f.repeat(at, s.Body.List)
	} else {
		f.line("for (;;) {")
		f.out = append(f.out, test...)
		if condition != "" {
			f.line("if (!(%s)) break;", condition)
		}
		f.line("{")
		f.block(s.Body.List)
		f.line("}")
		if at.nextUsed {
			f.line("%s:;", at.continueTo)
		}
		// Each iteration has its own copy of a variable that a closure kept.
		for _, object := range own {
			variable := subst(object.Type(), f.with)
			t := f.g.c(variable)
			name := strings.TrimSuffix(strings.TrimPrefix(f.names[object], "(*"), ")")
			copied := f.next("copy")
			f.line("%s *%s = %s;", t, copied, f.g.allocate(variable, ""))
			f.line("*%s = *%s;", copied, name)
			f.line("%s = %s;", name, copied)
		}
		if len(own) > 0 {
			step()
		} else {
			f.out = append(f.out, post...)
		}
	}
	f.line("}")
	f.leave(at)
	f.line("}")
}

// A range assignment snapshots both iteration values and evaluates both
// destinations before either store. The first store may change the index
// of the second, or even overwrite the element being iterated.
func (f *fn) rangeAssign(s *ast.RangeStmt, key string, kt types.Type, value string, vt types.Type) {
	targets := [2]ast.Expr{s.Key, s.Value}
	values := [2]string{key, value}
	kinds := [2]types.Type{kt, vt}
	var setters [2]func(string)
	define := s.Tok == token.DEFINE
	for i, e := range targets {
		if id, ok := e.(*ast.Ident); ok && id.Name == "_" {
			targets[i] = nil
		} else if e != nil && !define {
			values[i] = f.tmp(kinds[i], values[i])
		}
	}
	if !define {
		for i, e := range targets {
			if e != nil {
				setters[i] = f.target(e)
			}
		}
	}
	for i, e := range targets {
		if setters[i] != nil {
			setters[i](f.convert(values[i], kinds[i], f.t(e)))
		} else if e != nil {
			f.store(e, values[i], kinds[i], define)
		}
	}
}

func (f *fn) ranges(s *ast.RangeStmt, label string) {
	t := f.t(s.X)
	f.line("{")
	at := f.enter(label, true)
	at.natural = true
	integer := types.Typ[types.Int]
	i := f.next("i")
	array := func(items string, elem types.Type, count string) {
		f.line("for (int64_t %s = 0; %s < %s; %s++) {", i, i, count, i)
		f.rangeAssign(s, i, integer, fmt.Sprintf("%s[%s]", items, i), elem)
	}
	switch u := under(t).(type) {
	case *types.Basic:
		if u.Info()&types.IsString != 0 {
			text := f.tmp(t, f.expr(s.X))
			width, r := f.next("width"), f.next("rune")
			f.line("int64_t %s = 0;", width)
			f.line("for (int64_t %s = 0; %s < %s.n; %s += %s) {", i, i, text, i, width)
			f.line("int32_t %s = %s.p[%s];", r, text, i)
			f.line("%s = 1;", width)
			f.line("if (%s >= 128) %s = go_decode(%s, %s, &%s);", r, r, text, i, width)
			f.rangeAssign(s, i, integer, r, types.Typ[types.Int32])
			break
		}
		kind := t
		if u.Info()&types.IsUntyped != 0 {
			kind = integer
			if s.Key != nil {
				kind = f.t(s.Key)
			}
		}
		end := f.tmp(kind, f.convert(f.expr(s.X), t, kind))
		f.line("for (%s %s = 0; %s < %s; %s++) {", f.g.c(kind), i, i, end, i)
		f.rangeAssign(s, i, kind, "", nil)
	case *types.Slice:
		items := f.tmp(t, f.expr(s.X))
		array(items+".p", u.Elem(), items+".n")
	case *types.Array:
		if s.Value == nil {
			if runs(s.X) {
				f.tmp(t, f.expr(s.X))
			}
			array("", nil, fmt.Sprint(u.Len()))
			break
		}
		items := f.tmp(t, f.expr(s.X))
		array(items+".v", u.Elem(), fmt.Sprint(u.Len()))
	case *types.Pointer:
		of := under(u.Elem()).(*types.Array)
		items := f.tmp(t, f.expr(s.X))
		if id, ok := s.Value.(*ast.Ident); of.Len() != 0 && s.Value != nil && (!ok || id.Name != "_") {
			f.line("GO_CHECK(%s);", items)
		}
		array(items+"->v", of.Elem(), fmt.Sprint(of.Len()))
	case *types.Map:
		m := f.tmp(t, f.expr(s.X))
		f.line("for (int64_t %s = 0; go_map_next(%s, &%s); %s++) {", i, m, i, i)
		f.rangeAssign(s, fmt.Sprintf("*(%s *)go_map_key(%s, %s)", f.g.c(u.Key()), m, i), u.Key(),
			fmt.Sprintf("*(%s *)go_map_value(%s, %s)", f.g.c(u.Elem()), m, i), u.Elem())
	case *types.Chan:
		c := f.tmp(t, f.expr(s.X))
		item := f.next("item")
		f.line("for (;;) {")
		f.line("%s %s = %s;", f.g.c(u.Elem()), item, f.g.zero(u.Elem()))
		f.line("if (!go_receive(%s, &%s)) break;", c, item)
		f.rangeAssign(s, item, u.Elem(), "", nil)
	case *types.Signature:
		f.scopes = f.scopes[:len(f.scopes)-1]
		f.rangeFunction(s, u, label)
		f.line("}")
		return
	default:
		unsupported(s.Pos(), "range over %s is not supported yet", t)
	}
	f.repeat(at, s.Body.List)
	f.line("}")
	f.leave(at)
	f.line("}")
}

// runs reports whether evaluating E can do more than read memory.
func runs(e ast.Expr) bool {
	found := false
	ast.Inspect(e, func(n ast.Node) bool {
		switch n := n.(type) {
		case *ast.CallExpr:
			found = true
		case *ast.UnaryExpr:
			found = found || n.Op == token.ARROW
		}
		return !found
	})
	return found
}

// repeat emits the body of a loop whose C form steps by itself.
func (f *fn) repeat(at *scope, list []ast.Stmt) {
	f.braces(list)
	if at.nextUsed {
		f.line("%s:;", at.continueTo)
	}
}

func (f *fn) switches(s *ast.SwitchStmt, label string) {
	f.line("{")
	if s.Init != nil {
		f.stmt(s.Init)
	}
	tag, kind := "", types.Type(nil)
	if s.Tag != nil {
		kind = types.Default(f.t(s.Tag))
		tag = f.tmp(kind, f.convert(f.expr(s.Tag), f.t(s.Tag), kind))
	}
	at := f.enter(label, false)
	names := make([]string, len(s.Body.List))
	other := -1
	for i, clause := range s.Body.List {
		names[i] = f.next("case")
		list := clause.(*ast.CaseClause).List
		if list == nil {
			other = i
		}
		for _, e := range list {
			test := ""
			if tag == "" && !isInterface(f.t(e)) {
				test = f.expr(e)
			} else if tag == "" {
				test = f.equal(e.Pos(), f.expr(e), "1", f.t(e), types.Typ[types.Bool])
			} else {
				test = f.equal(e.Pos(), tag, f.expr(e), kind, f.t(e))
			}
			f.line("if (%s) goto %s;", test, names[i])
		}
	}
	f.clauses(at, s.Body.List, names, other, nil)
	f.leave(at)
	f.line("}")
}

func (f *fn) clauses(at *scope, list []ast.Stmt, names []string, other int, before func(int)) {
	at.breakUsed = true
	if other >= 0 {
		f.line("goto %s;", names[other])
	} else {
		f.line("goto %s;", at.breakTo)
	}
	for i, clause := range list {
		if i+1 < len(names) {
			at.continueTo = names[i+1]
		}
		f.line("%s: {", names[i])
		if before != nil {
			before(i)
		}
		switch clause := clause.(type) {
		case *ast.CaseClause:
			f.block(clause.Body)
		case *ast.CommClause:
			f.block(clause.Body)
		}
		f.line("goto %s;", at.breakTo)
		f.line("}")
	}
}

func (f *fn) typeSwitch(s *ast.TypeSwitchStmt, label string) {
	f.line("{")
	if s.Init != nil {
		f.stmt(s.Init)
	}
	var x ast.Expr
	switch a := s.Assign.(type) {
	case *ast.ExprStmt:
		x = a.X
	case *ast.AssignStmt:
		x = a.Rhs[0]
	}
	x = x.(*ast.TypeAssertExpr).X
	from := f.t(x)
	value := f.tmp(from, f.expr(x))
	at := f.enter(label, false)
	names := make([]string, len(s.Body.List))
	other := -1
	for i, clause := range s.Body.List {
		names[i] = f.next("case")
		list := clause.(*ast.CaseClause).List
		if list == nil {
			other = i
		}
		for _, e := range list {
			f.line("if (%s) goto %s;", f.holds(value, f.t(e)), names[i])
		}
	}
	f.clauses(at, s.Body.List, names, other, func(i int) {
		clause := s.Body.List[i].(*ast.CaseClause)
		object := f.info.Implicits[clause]
		if object == nil {
			return
		}
		to := subst(object.Type(), f.with)
		if isInterface(to) {
			f.local(object, value)
		} else {
			f.local(object, f.unbox(value, to))
		}
	})
	f.leave(at)
	f.line("}")
}

// later makes a closure that performs CALL with its operands evaluated now. It
// lives in the function itself when it runs at most ONCE before the end of it.
func (f *fn) later(call *ast.CallExpr, once, deferred bool) string {
	if literal, ok := ast.Unparen(call.Fun).(*ast.FuncLit); ok && len(call.Args) == 0 && f.sigOf(call.Fun).Results().Len() == 0 {
		f.onStack = once
		return f.expr(literal)
	}
	name := f.next("deferred")
	inner := &fn{g: f.g, info: f.info, with: f.with, sig: f.sig, names: map[types.Object]string{}, boxed: f.boxed}
	env := f.next("env")
	if tv := f.info.Types[ast.Unparen(call.Fun)]; tv.IsBuiltin() {
		call = f.builtinArgs(call)
		// Each operand becomes a variable of the closure.
		plainCall := *call
		// Builtins such as recover still need their result type when the
		// synthetic call discards it in a deferred closure.
		f.info.Types[&plainCall] = f.info.Types[call]
		plainCall.Args = append([]ast.Expr(nil), call.Args...)
		var fields, stores []string
		// A deferred recover runs at the level of the function containing
		// the defer. It can see its caller's panic only on a normal return
		// (including a return after recovering a nested panic).
		if id, ok := ast.Unparen(call.Fun).(*ast.Ident); deferred && ok && id.Name == "recover" && f.called != "" {
			fields = append(fields, "GoFrame *caller;", "GoFrame *owner;")
			stores = append(stores, fmt.Sprintf("%s->caller = %s;", env, f.called), fmt.Sprintf("%s->owner = %s;", env, f.frame))
			inner.called = "(env->owner->panicking && !env->owner->recovered ? 0 : env->caller)"
		}
		for i, a := range call.Args {
			if tv := f.info.Types[a]; tv.IsType() || tv.Value != nil || isNil(tv.Type) {
				continue
			}
			v := types.NewVar(token.NoPos, nil, "operand", f.t(a))
			name := ast.NewIdent("operand")
			f.info.Uses[name], f.info.Types[name] = v, types.TypeAndValue{Type: f.t(a)}
			inner.names[v] = fmt.Sprintf("env->a%d", i)
			fields = append(fields, fmt.Sprintf("%s a%d;", f.g.c(f.t(a)), i))
			stores = append(stores, fmt.Sprintf("%s->a%d = %s;", env, i, f.expr(a)))
			plainCall.Args[i] = name
		}
		if value := inner.call(&plainCall, true); value != "" {
			inner.line("%s;", value)
		}
		f.onStack = once
		f.closure(name, env, fields, stores, "void", nil, inner.text())
		return "(GoFunc *)" + env
	}
	var fields, stores []string
	keep := func(t types.Type, value string) string {
		field := fmt.Sprintf("a%d", len(fields))
		fields = append(fields, f.g.c(t)+" "+field+";")
		stores = append(stores, fmt.Sprintf("%s->%s = %s;", env, field, value))
		return "env->" + field
	}
	body := f.callWith(call, keep, inner)
	inner.line("%s;", body)
	f.onStack = once
	f.closure(name, env, fields, stores, "void", nil, inner.text())
	return "(GoFunc *)" + env
}

// closure emits a function that receives its environment first and allocates
// that environment here.
func (f *fn) closure(name, env string, fields, stores []string, result string, params []string, body string) {
	kind := "E_" + name
	fmt.Fprintf(&f.g.prototypes, "struct %s;\nstatic %s %s(%s);\n", kind, result, name, strings.Join(append([]string{"struct " + kind + " *env"}, params...), ", "))
	fmt.Fprintf(&f.g.data, "struct %s {\n  GoFunc head;\n  %s\n};\n", kind, strings.Join(fields, "\n  "))
	fmt.Fprintf(&f.g.code, "static %s %s(%s) {\n%s}\n\n", result, name, strings.Join(append([]string{"struct " + kind + " *env"}, params...), ", "), body)
	if f.onStack {
		f.onStack = false
		f.hoisted = append(f.hoisted, fmt.Sprintf("struct %s %s_at;", kind, env))
		f.line("struct %s *%s = &%s_at;", kind, env, env)
	} else {
		f.line("struct %s *%s = go_new(sizeof(struct %s));", kind, env, kind)
	}
	f.line("%s->head.code = K_%s;", env, name)
	kinds := make([]string, len(params))
	for i, p := range params {
		kinds[i] = strings.TrimSpace(p[:strings.LastIndexByte(p, ' ')])
	}
	f.g.add(f.g.shape(result, kinds), name)
	f.out = append(f.out, stores...)
}

// exit leaves a loop over a function for a target outside its body.
func (f *fn) exit(s *ast.BranchStmt) {
	f.over.exits = append(f.over.exits, s)
	f.line("*env->exit = %d;", len(f.over.exits)+2)
	f.line("return 0;")
}

// captured shares with INNER the variables that BODY uses, or copies them.
func (f *fn) captured(inner *fn, body ast.Node, env string) (fields, stores []string) {
	var used []types.Object
	for object := range f.names {
		if _, shared := f.boxed[object]; shared && uses(f.info, body, object) {
			used = append(used, object)
		}
	}
	sort.Slice(used, func(i, j int) bool { return used[i].Pos() < used[j].Pos() })
	for i, object := range used {
		field, c := fmt.Sprintf("a%d", i), f.g.c(subst(object.Type(), f.with))
		if !f.boxed[object] {
			fields = append(fields, c+" "+field+";")
			stores = append(stores, fmt.Sprintf("%s->%s = %s;", env, field, f.names[object]))
			inner.names[object] = "env->" + field
			continue
		}
		fields = append(fields, c+" *"+field+";")
		stores = append(stores, fmt.Sprintf("%s->%s = &%s;", env, field, f.names[object]))
		inner.names[object] = "(*env->" + field + ")"
	}
	return
}

func (f *fn) rangeFunction(s *ast.RangeStmt, over *types.Signature, label string) {
	yield := under(over.Params().At(0).Type()).(*types.Signature)
	source := f.tmp(over, f.expr(s.X))
	name, env := f.next("body"), f.next("env")
	inner := &fn{g: f.g, info: f.info, with: f.with, sig: f.sig, names: map[types.Object]string{}, boxed: f.boxed,
		named: f.named, over: &yields{}, frame: "env->frame", scopes: []*scope{{label: label, loop: true, body: true}}}
	fields, stores := f.captured(inner, s, env)
	exit := f.next("exit")
	f.line("int32_t *%s = go_new(4);", exit)
	fields, stores = append(fields, "int32_t *exit;"), append(stores, fmt.Sprintf("%s->exit = %s;", env, exit))
	if f.frame != "" {
		fields, stores = append(fields, "GoFrame *frame;"), append(stores, fmt.Sprintf("%s->frame = %s;", env, f.frame))
	}
	if f.called != "" {
		inner.called = "env->called"
		fields, stores = append(fields, "GoFrame *called;"), append(stores, fmt.Sprintf("%s->called = %s;", env, f.called))
	}
	// Go lowers range-over-func targets to successive assignments in
	// the yield callback, so the second target sees the first store.
	for i, e := range []ast.Expr{s.Key, s.Value} {
		if e != nil {
			inner.store(e, fmt.Sprintf("p%d", i), yield.Params().At(i).Type(), s.Tok == token.DEFINE)
		}
	}
	inner.block(s.Body.List)
	inner.line("return 1;")
	results, ret := subst(f.sig.Results(), f.with).(*types.Tuple), ""
	if inner.over.ret && results.Len() > 0 {
		ret = f.next("ret")
		record := "R_" + ret
		var body strings.Builder
		for i := range results.Len() {
			fmt.Fprintf(&body, "  %s r%d;\n", f.g.c(results.At(i).Type()), i)
		}
		fmt.Fprintf(&f.g.data, "struct %s {\n%s};\n", record, body.String())
		f.line("struct %s *%s = go_new(sizeof(struct %s));", record, ret, record)
		fields, stores = append(fields, "struct "+record+" *ret;"), append(stores, fmt.Sprintf("%s->ret = %s;", env, ret))
	}
	params, _ := f.g.params(yield)
	f.closure(name, env, fields, stores, "bool", params, inner.text())
	f.line("%s(%s->code, %s, &%s->head);", f.g.shapeOf(over).name, source, source, env)
	if inner.over.ret {
		var values []string
		for i := range results.Len() {
			values = append(values, fmt.Sprintf("%s->r%d", ret, i))
		}
		f.line("if (*%s == 1) {", exit)
		f.finish(values, false)
		f.line("}")
	}
	if inner.over.bare {
		f.line("if (*%s == 2) {", exit)
		f.finish(f.results, true)
		f.line("}")
	}
	for i, branch := range inner.over.exits {
		f.line("if (*%s == %d) {", exit, i+3)
		f.branch(branch)
		f.line("}")
	}
}

func (f *fn) selects(s *ast.SelectStmt, label string) {
	f.line("{")
	at := f.enter(label, false)
	list := s.Body.List
	names := make([]string, len(list))
	other := -1
	cases, ok := f.next("cases"), f.next("ok")
	type received struct {
		value string
		elem  types.Type
	}
	got := make([]received, len(list))
	var set []string
	var index []int
	for i, clause := range list {
		names[i] = f.next("case")
		var c, data string
		send := 0
		receive := func(e ast.Expr) {
			x := ast.Unparen(e).(*ast.UnaryExpr).X
			elem := under(f.t(x)).(*types.Chan).Elem()
			c = f.tmp(f.t(x), f.expr(x))
			got[i] = received{f.tmp(elem, f.g.zero(elem)), elem}
			data = got[i].value
		}
		switch comm := clause.(*ast.CommClause).Comm.(type) {
		case nil:
			other = i
			continue
		case *ast.SendStmt:
			elem := under(f.t(comm.Chan)).(*types.Chan).Elem()
			c = f.tmp(f.t(comm.Chan), f.expr(comm.Chan))
			data, send = f.tmp(elem, f.convert(f.expr(comm.Value), f.t(comm.Value), elem)), 1
		case *ast.ExprStmt:
			receive(comm.X)
		case *ast.AssignStmt:
			receive(comm.Rhs[0])
		}
		set = append(set, fmt.Sprintf("{%s, &%s, %d}", c, data, send))
		index = append(index, i)
	}
	f.line("bool %s = false;", ok)
	chosen, wait := f.next("chosen"), 1
	if other >= 0 {
		wait = 0
	}
	if len(set) == 0 {
		f.line("int %s = go_select(0, 0, %d, &%s);", chosen, wait, ok)
	} else {
		f.line("GoCase %s[] = {%s};", cases, strings.Join(set, ", "))
		f.line("int %s = go_select(%s, %d, %d, &%s);", chosen, cases, len(set), wait, ok)
	}
	for n, i := range index {
		f.line("if (%s == %d) goto %s;", chosen, n, names[i])
	}
	f.clauses(at, list, names, other, func(i int) {
		if a, isAssign := list[i].(*ast.CommClause).Comm.(*ast.AssignStmt); isAssign {
			f.store(a.Lhs[0], got[i].value, got[i].elem, a.Tok == token.DEFINE)
			if len(a.Lhs) > 1 {
				f.store(a.Lhs[1], ok, types.Typ[types.Bool], a.Tok == token.DEFINE)
			}
		}
	})
	f.leave(at)
	f.line("}")
}
