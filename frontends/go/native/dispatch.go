package main

import (
	"fmt"
	"go/types"
	"strings"
)

// A shape is the C type of code behind closures and interface methods. Such code
// is a number, and one function per shape switches over it. A call through a
// function value is then an ordinary typed call.
type shape struct {
	name, result string
	params       []string // After the environment or receiver.
	code         []string
}

// The runtime calls these shapes itself.
var runtimeShapes = map[string]string{
	"void()":                         "go_call_plain",
	"void(GoAny, uint64_t, int64_t)": "go_fire",
	"GoString()":                     "go_describe",
}

func (g *gen) shape(result string, params []string) *shape {
	key := result + "(" + strings.Join(params, ", ") + ")"
	s := g.shapes[key]
	if s == nil {
		name := runtimeShapes[key]
		if name == "" {
			name = fmt.Sprintf("call_%d", len(g.shapes))
		}
		s = &shape{name: name, result: result, params: params}
		g.shapes[key] = s
		g.shapeOrder = append(g.shapeOrder, s)
		fmt.Fprintf(&g.prototypes, "%s;\n", s.head())
	}
	return s
}

func (g *gen) shapeOf(sig *types.Signature) *shape {
	var params []string
	for i := range sig.Params().Len() {
		params = append(params, g.c(sig.Params().At(i).Type()))
	}
	return g.shape(g.result(sig), params)
}

// add gives a function its number.
func (g *gen) add(s *shape, name string) {
	g.codes++
	s.code = append(s.code, name)
	fmt.Fprintf(&g.prototypes, "enum { K_%s = %d };\n", name, g.codes)
}

func (s *shape) head() string {
	head := "static " + s.result + " " + s.name + "(GoCode code, void *env"
	for i, p := range s.params {
		head += fmt.Sprintf(", %s p%d", p, i)
	}
	return head + ")"
}

func (s *shape) define(out *strings.Builder) {
	args := "env"
	for i := range s.params {
		args += fmt.Sprintf(", p%d", i)
	}
	fmt.Fprintf(out, "%s {\n  switch (code) {\n", s.head())
	for _, name := range s.code {
		if s.result == "void" {
			fmt.Fprintf(out, "  case K_%s: %s(%s); return;\n", name, name, args)
		} else {
			fmt.Fprintf(out, "  case K_%s: return %s(%s);\n", name, name, args)
		}
	}
	out.WriteString("  }\n  go_nil();\n")
	if s.result != "void" {
		fmt.Fprintf(out, "  %s none = {0};\n  return none;\n", s.result)
	}
	out.WriteString("}\n\n")
}
