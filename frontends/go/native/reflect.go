package main

import (
	"fmt"
	"go/token"
	"go/types"
	"strings"
)

// A method value captures its receiver. A method expression accepts the
// receiver as argument zero, including for methods promoted by embedding.
func methodSignature(recv types.Type, sig *types.Signature) *types.Signature {
	params := sig.Params()
	if recv != nil {
		vars := []*types.Var{types.NewVar(token.NoPos, nil, "", recv)}
		for i := range params.Len() {
			vars = append(vars, params.At(i))
		}
		params = types.NewTuple(vars...)
	}
	return types.NewSignatureType(nil, nil, nil, params, sig.Results(), sig.Variadic())
}

// Both forms use the interface wrapper, which already handles promoted
// methods, pointer indirection, generics and the concrete receiver ABI.
func (g *gen) reflectMethod(recv types.Type, sig *types.Signature, wrapper string) string {
	bound, expr := methodSignature(nil, sig), methodSignature(recv, sig)
	emit := func(name string, typ *types.Signature, receiver string, skip int) {
		params, args := g.params(typ)
		params = append([]string{"void *env"}, params...)
		args = append([]string{receiver}, args[skip:]...)
		head := fmt.Sprintf("static %s %s(%s)", g.result(typ), name, strings.Join(params, ", "))
		prefix := ""
		if typ.Results().Len() != 0 {
			prefix = "return "
		}
		fmt.Fprintf(&g.prototypes, "%s;\n", head)
		fmt.Fprintf(&g.code, "%s {\n  %s%s(%s);\n}\n", head, prefix, wrapper, strings.Join(args, ", "))
		g.add(g.shapeOf(typ), name)
	}
	receiver := "&p0"
	if pointee(recv) != nil {
		receiver = "p0"
	}
	emit(wrapper+"_bound", bound, "((GoBoundMethod *)env)->receiver", 0)
	emit(wrapper+"_expr", expr, receiver, 1)
	return fmt.Sprintf(", K_%s_bound, K_%s_expr, %s, %s", wrapper, wrapper, g.box(bound), g.box(expr))
}

// The Go side checks assignability and constructs storage for each argument
// and result. Unpack those slots using the same typed calls as ordinary Go
// closures. No host function addresses or runtime casts between signatures.
func (g *gen) reflectDispatch() {
	const head = "static void gort_internal_reflectlite_invoke(void *type, void *closure, void **in, void **out)"
	fmt.Fprintf(&g.prototypes, "%s;\n", head)
	var b strings.Builder
	fmt.Fprintf(&b, "%s {\n  GoFunc *fn = closure;\n", head)
	for _, d := range g.descriptorOrder {
		sig, ok := under(d.go_).(*types.Signature)
		if !ok {
			continue
		}
		shape := g.shapeOf(sig)
		if len(shape.code) == 0 {
			continue
		}
		fmt.Fprintf(&b, "  if (type == &%s) {\n    ", d.name)
		results := sig.Results()
		if results.Len() > 0 {
			fmt.Fprintf(&b, "%s result = ", shape.result)
		}
		fmt.Fprintf(&b, "%s(fn->code, fn", shape.name)
		for i, t := range shape.params {
			fmt.Fprintf(&b, ", *(%s *)in[%d]", t, i)
		}
		b.WriteString(");\n")
		for i := range results.Len() {
			value := "result"
			if results.Len() > 1 {
				value += fmt.Sprintf(".r%d", i)
			}
			fmt.Fprintf(&b, "    *(%s *)out[%d] = %s;\n", g.c(results.At(i).Type()), i, value)
		}
		b.WriteString("    return;\n  }\n")
	}
	b.WriteString("  go_panic_text(\"reflect: missing function signature\");\n}\n")
	g.code.WriteString(b.String())
}
