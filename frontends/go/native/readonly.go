package main

import (
	"go/ast"
	"go/token"
	"go/types"
	"slices"
)

// readsBytes proves a parameter only observes the contents and length of a
// []byte. Escape analysis alone cannot rule out a write through a local alias.
// Reject aliases, address-taking, nil tests and unknown or recursive calls.
func (g *gen) readsBytes(fn *types.Func, index int) bool {
	fn = fn.Origin()
	key := paramKey{fn, index}
	if answer, ok := g.readOnly[key]; ok {
		return answer
	}
	g.readOnly[key] = false
	decl := g.declared[fn]
	sig := fn.Signature()
	if decl == nil || decl.Body == nil || sig.Recv() != nil || index >= sig.Params().Len() {
		return false
	}
	param := sig.Params().At(index)
	if !types.Identical(param.Type(), types.NewSlice(types.Typ[types.Byte])) {
		return false
	}
	info := g.home[fn.Pkg()].info
	up := g.parents(decl.Body)
	for n := range up {
		if id, ok := n.(*ast.Ident); ok && info.Uses[id] == param && !g.readUse(info, up, id) {
			return false
		}
	}
	g.readOnly[key] = true
	return true
}

func (g *gen) readUse(info *types.Info, up map[ast.Node]ast.Node, e ast.Expr) bool {
	switch p := up[e].(type) {
	case *ast.ParenExpr:
		return g.readUse(info, up, p)
	case *ast.SliceExpr:
		return p.X == e && g.readUse(info, up, p)
	case *ast.RangeStmt:
		return p.X == e
	case *ast.IndexExpr:
		// A byte is a value unless the index denotes a writable location.
		e = p
		for {
			paren, ok := up[e].(*ast.ParenExpr)
			if !ok {
				break
			}
			e = paren
		}
		switch use := up[e].(type) {
		case *ast.AssignStmt:
			return !slices.Contains(use.Lhs, e)
		case *ast.IncDecStmt, *ast.RangeStmt:
			return false
		case *ast.UnaryExpr:
			return use.Op != token.AND
		}
		return true
	case *ast.CallExpr:
		i := slices.Index(p.Args, e)
		if i < 0 {
			return false
		}
		var name *ast.Ident
		switch x := ast.Unparen(p.Fun).(type) {
		case *ast.Ident:
			name = x
		case *ast.SelectorExpr:
			name = x.Sel
		default:
			return false
		}
		switch callee := info.Uses[name].(type) {
		case *types.Builtin:
			switch callee.Name() {
			case "len", "cap":
				return true
			case "append":
				return i == 1 && p.Ellipsis.IsValid()
			case "copy":
				return i == 1
			}
		case *types.Func:
			return g.readsBytes(callee, i)
		}
	}
	return false
}
