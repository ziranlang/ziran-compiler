package main

import (
	"go/ast"
	"go/token"
	"go/types"
	"maps"
)

// A variable whose address is taken can stay on the stack when nothing keeps
// that address. This follows the address through one function, and through the
// parameters of the functions it is passed to.

type level int

const (
	stays level = iota
	returned
	escapes
)

// The largest variable kept on the stack, and copied into a closure.
const (
	stackLimit = 4096
	copyLimit  = 128
)

type paramKey struct {
	fn    *types.Func
	index int // -1 is the receiver.
}

// A flow follows addresses inside one function body.
type flow struct {
	g    *gen
	info *types.Info
	root ast.Node
	up   map[ast.Node]ast.Node
	from token.Pos // Variables declared before this can outlive the object.
	seen map[types.Object]bool
}

func (g *gen) parents(root ast.Node) map[ast.Node]ast.Node {
	if up := g.trees[root]; up != nil {
		return up
	}
	up := map[ast.Node]ast.Node{}
	var open []ast.Node
	ast.Inspect(root, func(n ast.Node) bool {
		if n == nil {
			open = open[:len(open)-1]
			return true
		}
		if len(open) > 0 {
			up[n] = open[len(open)-1]
		}
		open = append(open, n)
		return true
	})
	g.trees[root] = up
	return up
}

// leaks tells what a declared function does with the address in a parameter. Functions
// that call each other start as if they kept nothing, and all of them are followed again
// until no answer changes.
func (g *gen) leaks(fn *types.Func, index int) level {
	key := paramKey{fn.Origin(), index}
	if known, ok := g.leaking[key]; ok {
		return known
	}
	if g.guess != nil {
		return g.follow(key)
	}
	g.guess = map[paramKey]level{}
	for again := true; again; {
		before := maps.Clone(g.guess)
		g.followed = map[paramKey]bool{}
		g.follow(key)
		// A newly discovered escape may cut off traversal of another
		// branch. Finish every parameter before caching its result.
		for other := range before {
			g.follow(other)
		}
		again = !maps.Equal(before, g.guess)
	}
	maps.Copy(g.leaking, g.guess)
	g.guess, g.followed = nil, nil
	return g.leaking[key]
}

func (g *gen) follow(key paramKey) level {
	if g.followed[key] {
		return g.guess[key]
	}
	g.followed[key] = true
	g.guess[key] = max(g.guess[key], g.parameter(key.fn, key.index))
	return g.guess[key]
}

func (g *gen) parameter(fn *types.Func, index int) level {
	decl := g.declared[fn]
	if decl == nil || decl.Body == nil || fn.Pkg() == nil {
		return escapes
	}
	v := fn.Signature().Recv()
	if index >= 0 {
		v = fn.Signature().Params().At(index)
	}
	a := &flow{g, g.home[fn.Pkg()].info, decl.Body, g.parents(decl.Body), token.NoPos, map[types.Object]bool{}}
	return a.variable(v)
}

func (a *flow) t(e ast.Expr) types.Type { return types.Unalias(a.info.TypeOf(e)) }

// variable follows all uses of V, which holds the address.
func (a *flow) variable(v types.Object) level {
	if a.seen[v] {
		return stays
	}
	a.seen[v] = true
	most := stays
	for n := range a.up {
		if name, ok := n.(*ast.Ident); ok && most != escapes && a.info.Uses[name] == v {
			if a.inClosure(name, v) {
				return escapes
			}
			most = max(most, a.value(name))
		}
	}
	return most
}

// inClosure tells whether N is in a closure that was made outside of V's scope.
func (a *flow) inClosure(n ast.Node, v types.Object) bool {
	for n = a.up[n]; n != nil; n = a.up[n] {
		closure := false
		switch n := n.(type) {
		case *ast.FuncLit:
			closure = true
		case *ast.RangeStmt:
			_, closure = under(a.t(n.X)).(*types.Signature)
		}
		if closure && (v.Pos() < n.Pos() || v.Pos() > n.End()) {
			return true
		}
	}
	return false
}

// value follows an expression whose value is the address.
func (a *flow) value(n ast.Expr) level {
	switch p := a.up[n].(type) {
	case *ast.ParenExpr:
		return a.value(p)
	case *ast.ExprStmt:
		return stays
	case *ast.StarExpr:
		return a.place(p)
	case *ast.SelectorExpr:
		if s := a.info.Selections[p]; s != nil && s.Kind() == types.FieldVal {
			return a.place(p)
		} else if s != nil && s.Kind() == types.MethodVal {
			return a.method(p, s)
		}
	case *ast.IndexExpr:
		if p.X == n && elements(a.t(n)) {
			return a.place(p)
		}
	case *ast.SliceExpr:
		if p.X == n {
			return a.value(p)
		}
	case *ast.BinaryExpr:
		if p.Op == token.EQL || p.Op == token.NEQ {
			return stays
		}
	case *ast.RangeStmt:
		if p.X == n && elements(a.t(n)) {
			return stays
		}
	case *ast.ReturnStmt:
		return returned
	case *ast.AssignStmt:
		for i, e := range p.Lhs {
			if e == n {
				return stays
			}
			if len(p.Lhs) == len(p.Rhs) && p.Rhs[i] == n {
				return a.into(e)
			}
		}
	case *ast.ValueSpec:
		for i, name := range p.Names {
			if len(p.Names) == len(p.Values) && p.Values[i] == n {
				return a.into(name)
			}
		}
	case *ast.CallExpr:
		return a.argument(p, n)
	}
	return escapes
}

func elements(t types.Type) bool {
	if p := pointee(t); p != nil {
		_, ok := under(p).(*types.Array)
		return ok
	}
	_, ok := under(t).(*types.Slice)
	return ok
}

// into follows the address into another variable of the same function.
func (a *flow) into(e ast.Expr) level {
	name, ok := ast.Unparen(e).(*ast.Ident)
	if !ok {
		return escapes
	}
	if name.Name == "_" {
		return stays
	}
	v, ok := a.info.ObjectOf(name).(*types.Var)
	if !ok || v.Kind() == types.ResultVar || v.Pkg() == nil || v.Parent() == v.Pkg().Scope() || v.Pos() < a.from {
		return escapes
	}
	return a.variable(v)
}

// place follows an expression that names memory inside the object.
func (a *flow) place(n ast.Expr) level {
	switch p := a.up[n].(type) {
	case *ast.ParenExpr:
		return a.place(p)
	case *ast.SelectorExpr:
		if pointee(a.t(n)) != nil || isInterface(a.t(n)) {
			return stays
		}
		if s := a.info.Selections[p]; s != nil && s.Kind() == types.FieldVal {
			return a.place(p)
		} else if s != nil && s.Kind() == types.MethodVal {
			return a.method(p, s)
		}
		return escapes
	case *ast.IndexExpr:
		if _, ok := under(a.t(n)).(*types.Array); ok && p.X == n {
			return a.place(p)
		}
	case *ast.SliceExpr:
		if _, ok := under(a.t(n)).(*types.Array); ok && p.X == n {
			return a.value(p)
		}
	case *ast.UnaryExpr:
		if p.Op == token.AND {
			return a.value(p)
		}
	}
	return stays
}

// method follows the address into the receiver of a method.
func (a *flow) method(e *ast.SelectorExpr, s *types.Selection) level {
	m, ok := s.Obj().(*types.Func)
	if !ok || m.Signature().Recv() == nil || isInterface(m.Signature().Recv().Type()) {
		return escapes
	}
	call, ok := a.up[e].(*ast.CallExpr)
	if !ok || call.Fun != e {
		return escapes
	}
	if pointee(m.Signature().Recv().Type()) == nil {
		return stays
	}
	return a.result(call, a.g.leaks(m, -1))
}

// result follows the address out of a call that can return it.
func (a *flow) result(call *ast.CallExpr, leaks level) level {
	switch a.up[call].(type) {
	case *ast.GoStmt, *ast.DeferStmt:
		return escapes
	}
	if leaks == returned {
		if _, several := a.t(call).(*types.Tuple); !several {
			return a.value(call)
		}
		if _, dropped := a.up[call].(*ast.ExprStmt); !dropped {
			return escapes
		}
		return stays
	}
	return leaks
}

// argument follows the address into a call.
func (a *flow) argument(call *ast.CallExpr, n ast.Expr) level {
	index := -1
	for i, e := range call.Args {
		if e == n {
			index = i
		}
	}
	if index < 0 {
		return escapes
	}
	fun := ast.Unparen(call.Fun)
	if tv := a.info.Types[fun]; tv.IsType() {
		if _, slice := under(a.t(n)).(*types.Slice); slice && isString(a.t(call)) {
			return stays
		}
		return a.value(call)
	} else if tv.IsBuiltin() {
		return a.builtin(call, fun, index)
	}
	name, ok := fun.(*ast.Ident)
	if index, generic := fun.(*ast.IndexExpr); generic {
		name, ok = ast.Unparen(index.X).(*ast.Ident)
	}
	if selector, qualified := fun.(*ast.SelectorExpr); qualified {
		// In T.Method(t, ...) the first argument is the receiver.
		s := a.info.Selections[selector]
		name, ok = selector.Sel, s == nil || s.Kind() == types.MethodVal
	}
	if !ok {
		return escapes
	}
	fn, ok := a.info.Uses[name].(*types.Func)
	if !ok {
		return escapes
	}
	if fn.FullName() == "internal/abi.NoEscape" {
		return stays
	}
	sig := fn.Signature()
	if recv := sig.Recv(); recv != nil && isInterface(recv.Type()) {
		return escapes
	}
	if sig.Variadic() && index >= sig.Params().Len()-1 && !call.Ellipsis.IsValid() {
		return escapes
	}
	return a.result(call, a.g.leaks(fn, index))
}

func (a *flow) builtin(call *ast.CallExpr, fun ast.Expr, index int) level {
	switch x := fun.(type) {
	case *ast.Ident:
		switch x.Name {
		case "len", "cap", "copy", "clear":
			return stays
		case "append":
			if index == 0 {
				return a.value(call)
			}
			if call.Ellipsis.IsValid() {
				return stays
			}
		}
	case *ast.SelectorExpr: // Of package unsafe.
		return a.value(call)
	}
	return escapes
}

// root strips the fields and elements that lie inside a variable.
func (f *fn) root(e ast.Expr) *types.Var {
	for {
		switch x := e.(type) {
		case *ast.ParenExpr:
			e = x.X
			continue
		case *ast.SelectorExpr:
			if s := f.info.Selections[x]; s != nil && s.Kind() == types.FieldVal && pointee(f.info.TypeOf(x.X)) == nil {
				e = x.X
				continue
			}
		case *ast.IndexExpr:
			if _, ok := under(subst(f.info.TypeOf(x.X), f.with)).(*types.Array); ok {
				e = x.X
				continue
			}
		case *ast.Ident:
			v, _ := f.info.Uses[x].(*types.Var)
			return v
		}
		return nil
	}
}

// findBoxed collects the variables that outlive or are changed outside their C
// block. Those in f.boxed that map to true live on the heap. Those that map to
// false never change, so a closure copies them.
func (f *fn) findBoxed(root ast.Node) {
	if root == nil {
		return
	}
	var closures []ast.Node
	taken := map[*types.Var][]func(*flow) level{}
	shared, changed := map[*types.Var]bool{}, map[*types.Var]bool{}
	address := func(e ast.Expr, follow func(*flow) level) {
		if v := f.root(e); v != nil {
			taken[v] = append(taken[v], follow)
		}
	}
	change := func(e ast.Expr) {
		if v := f.root(e); v != nil {
			changed[v] = true
		}
	}
	var visit func(n ast.Node) bool
	visit = func(n ast.Node) bool {
		switch n := n.(type) {
		case *ast.FuncLit:
			closures = append(closures, n)
			ast.Inspect(n.Body, visit)
			closures = closures[:len(closures)-1]
			return false
		case *ast.AssignStmt:
			for _, e := range n.Lhs {
				change(e)
			}
		case *ast.IncDecStmt:
			change(n.X)
		case *ast.RangeStmt:
			if n.Tok == token.ASSIGN {
				change(n.Key)
				if n.Value != nil {
					change(n.Value)
				}
			}
			if _, ok := under(subst(f.info.TypeOf(n.X), f.with)).(*types.Signature); ok {
				ast.Inspect(n.X, visit)
				closures = append(closures, n)
				for _, part := range []ast.Node{n.Key, n.Value, n.Body} {
					if part != nil && part != ast.Expr(nil) {
						ast.Inspect(part, visit)
					}
				}
				closures = closures[:len(closures)-1]
				return false
			}
		case *ast.UnaryExpr:
			if n.Op == token.AND {
				address(n.X, func(a *flow) level { return a.value(n) })
			}
		case *ast.SliceExpr:
			if _, ok := under(subst(f.info.TypeOf(n.X), f.with)).(*types.Array); ok {
				address(n.X, func(a *flow) level { return a.value(n) })
			}
		case *ast.SelectorExpr:
			if s := f.info.Selections[n]; s != nil && s.Kind() == types.MethodVal && !isInterface(s.Recv()) && pointee(s.Recv()) == nil {
				if m := s.Obj().(*types.Func); m.Signature().Recv() != nil && pointee(m.Signature().Recv().Type()) != nil {
					address(n.X, func(a *flow) level { return a.method(n, s) })
				}
			}
		case *ast.Ident:
			if v, ok := f.info.Uses[n].(*types.Var); ok && len(closures) > 0 && !v.IsField() && v.Pkg() != nil && v.Parent() != v.Pkg().Scope() {
				if inner := closures[len(closures)-1]; v.Pos() < inner.Pos() || v.Pos() > inner.End() {
					shared[v] = true
				}
			}
		}
		return true
	}
	ast.Inspect(root, visit)
	size := func(v *types.Var) int64 { return sizes.Sizeof(subst(v.Type(), f.with)) }
	for v := range shared {
		f.boxed[v] = changed[v] || taken[v] != nil || v.Kind() == types.ResultVar || size(v) > copyLimit
	}
	for v, follow := range taken {
		if f.boxed[v] {
			continue
		}
		a := &flow{f.g, f.info, root, f.g.parents(root), v.Pos(), map[types.Object]bool{}}
		most := stays
		if size(v) > stackLimit {
			most = escapes
		}
		for _, one := range follow {
			most = max(most, one(a))
		}
		if most != stays {
			f.boxed[v] = true
		}
	}
}
