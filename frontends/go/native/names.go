package main

import (
	"fmt"
	"go/types"
	"strings"
)

func short(p *types.Package) string { return p.Name() }
func long(p *types.Package) string  { return p.Path() }

// spell writes T the way package reflect does, with aliases resolved, so that
// identical types always have the same spelling.
func spell(t types.Type, home func(*types.Package) string) string {
	list := func(tuple *types.Tuple, dots bool) string {
		parts := make([]string, tuple.Len())
		for i := range parts {
			of := tuple.At(i).Type()
			if s, ok := of.(*types.Slice); ok && dots && i == len(parts)-1 {
				parts[i] = "..." + spell(s.Elem(), home)
			} else {
				parts[i] = spell(of, home)
			}
		}
		return strings.Join(parts, ", ")
	}
	signature := func(s *types.Signature) string {
		text := "(" + list(s.Params(), s.Variadic()) + ")"
		switch results := list(s.Results(), false); s.Results().Len() {
		case 0:
			return text
		case 1:
			return text + " " + results
		default:
			return text + " (" + results + ")"
		}
	}
	switch u := types.Unalias(t).(type) {
	case *types.Basic:
		if u.Kind() == types.UnsafePointer {
			return "unsafe.Pointer"
		}
		if u.Info()&types.IsUntyped == 0 {
			return types.Typ[u.Kind()].Name()
		}
		return u.Name()
	case *types.Named:
		name := u.Obj().Name()
		if u.Obj().Pkg() != nil {
			if place := home(u.Obj().Pkg()); place != "" {
				name = place + "." + name
			}
		}
		if args := u.TypeArgs(); args.Len() > 0 {
			parts := make([]string, args.Len())
			for i := range parts {
				parts[i] = spell(args.At(i), long)
			}
			name += "[" + strings.Join(parts, ",") + "]"
		}
		return name
	case *types.TypeParam:
		return fmt.Sprintf("%s#%p", u.Obj().Name(), u)
	case *types.Pointer:
		return "*" + spell(u.Elem(), home)
	case *types.Slice:
		return "[]" + spell(u.Elem(), home)
	case *types.Array:
		return fmt.Sprintf("[%d]%s", u.Len(), spell(u.Elem(), home))
	case *types.Map:
		return "map[" + spell(u.Key(), home) + "]" + spell(u.Elem(), home)
	case *types.Chan:
		return [...]string{"chan ", "chan<- ", "<-chan "}[u.Dir()] + spell(u.Elem(), home)
	case *types.Signature:
		return "func" + signature(u)
	case *types.Tuple:
		return "(" + list(u, false) + ")"
	case *types.Struct:
		if u.NumFields() == 0 {
			return "struct {}"
		}
		parts := make([]string, u.NumFields())
		for i := range parts {
			f := u.Field(i)
			if !f.Embedded() {
				parts[i] = f.Name() + " "
			}
			parts[i] += spell(f.Type(), home)
			if u.Tag(i) != "" {
				parts[i] += " " + fmt.Sprintf("%q", u.Tag(i))
			}
		}
		return "struct { " + strings.Join(parts, "; ") + " }"
	case *types.Interface:
		if u.NumMethods() == 0 {
			return "interface {}"
		}
		parts := make([]string, u.NumMethods())
		for i := range parts {
			parts[i] = u.Method(i).Name() + signature(u.Method(i).Signature())
		}
		return "interface { " + strings.Join(parts, "; ") + " }"
	}
	return t.String()
}
