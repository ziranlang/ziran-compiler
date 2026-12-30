package main

import (
	"fmt"
	"go/types"
	"reflect"
	"strings"
)

// A plain record has a fixed set of members. Reject any type for which
// method dispatch, embedding, tag options or cycle detection can matter.
type jsonField struct {
	member string
	key    string
	typ    types.Type
}

func jsonRecord(t types.Type) []jsonField {
	if n, ok := types.Unalias(t).(*types.Named); ok && n.NumMethods() != 0 {
		return nil
	}
	s, ok := under(t).(*types.Struct)
	if !ok {
		return nil
	}
	var fields []jsonField
	names := map[string]bool{}
	for i := range s.NumFields() {
		field := s.Field(i)
		if field.Embedded() {
			return nil
		}
		tag := reflect.StructTag(s.Tag(i)).Get("json")
		if !field.Exported() || tag == "-" {
			continue
		}
		if tag == "" {
			tag = field.Name()
		}
		for _, c := range tag {
			if !(c >= 'a' && c <= 'z' || c >= 'A' && c <= 'Z' || c >= '0' && c <= '9' || c == '_' || c == '-') {
				return nil
			}
		}
		if names[tag] {
			return nil
		}
		names[tag] = true
		ft := types.Unalias(field.Type())
		if list, ok := ft.(*types.Slice); ok {
			ft = types.Unalias(list.Elem())
			if b, ok := ft.(*types.Basic); ok && b.Kind() == types.Uint8 {
				return nil
			}
		}
		b, ok := ft.(*types.Basic)
		if !ok || b.Info()&(types.IsString|types.IsInteger|types.IsBoolean) == 0 {
			return nil
		}
		key := `"` + tag + `":`
		fields = append(fields, jsonField{fieldName(s, i), key, field.Type()})
	}
	return fields
}

// Specialize only direct calls with a statically known dynamic type. The
// calling convention still boxes arguments once, in normal Go order.
func (g *gen) jsonCall(fn *types.Func, original string, t types.Type) string {
	if fn.Name() != "Marshal" {
		return original
	}
	elem := t
	list, array := types.Unalias(t).(*types.Slice)
	if array {
		elem = list.Elem()
	}
	fields := jsonRecord(elem)
	if len(fields) == 0 {
		return original
	}
	wire, opts := g.p.packages["encoding/json/internal/jsonwire"], g.p.packages["encoding/json/internal/jsonopts"]
	if wire == nil || opts == nil {
		return original
	}
	key := original + "_" + g.c(t)
	if g.jsonCalls == nil {
		g.jsonCalls = map[string]string{}
	}
	if name := g.jsonCalls[key]; name != "" {
		return name
	}
	bytes := g.c(types.NewSlice(types.Typ[types.Byte]))
	name := "typed_" + key
	g.jsonCalls[key] = name
	result := g.result(fn.Signature())
	head := fmt.Sprintf("static %s %s(GoAny input)", result, name)
	fmt.Fprintf(&g.prototypes, "%s;\n", head)
	var out strings.Builder
	emit := func(format string, a ...any) { fmt.Fprintf(&out, format+"\n", a...) }
	put := func(text string) { emit("  go_json_append(&b, %s, %d);", quote(text), len(text)) }
	emit("%s {", head)
	emit("  const %s *src = input.data;", g.c(t))
	emit("  GoBytes b = {0};")
	if array {
		emit("  if (!src->p) {")
		put("null")
		emit("  } else {")
		put("[")
		emit("  for (int64_t i = 0; i < src->n; i++) {")
		emit("  const %s *v = &src->p[i];", g.c(elem))
		emit("  if (i) {")
		put(",")
		emit("  }")
	} else {
		emit("  const %s *v = src;", g.c(elem))
	}
	for i, field := range fields {
		start := ","
		if i == 0 {
			start = "{"
		}
		put(start + field.key)
		value := "v->" + field.member
		typ := field.typ
		seq, isList := under(typ).(*types.Slice)
		emit("  {")
		if isList {
			emit("  if (!%s.p) {", value)
			put("null")
			emit("  } else {")
			put("[")
			emit("  for (int64_t j=0; j < %s.n; j++) {", value)
			emit("  if (j) {")
			put(",")
			emit("  }")
			value += ".p[j]"
			typ = seq.Elem()
		}
		info := basicInfo(typ)
		if info&types.IsBoolean != 0 {
			emit("  if (%s) {", value)
			put("true")
			emit("  } else {")
			put("false")
			emit("  }")
		} else {
			emit("  %s dst = {b.p,b.n,b.c};", bytes)
			if info&types.IsString != 0 {
				quoteFn := g.function(wire.types.Scope().Lookup("AppendQuote").(*types.Func), nil)
				flags := g.global(opts.types.Scope().Lookup("DefaultOptionsV1").(*types.Var))
				emit("  %s text = {(uint8_t *)%s.p,%s.n,%s.n};", bytes, value, value, value)
				emit("  %s quoted = %s(dst, text, &%s.Flags_0);", result, quoteFn, flags)
				emit("  if (quoted.r1.t) return quoted;")
				emit("  dst = quoted.r0;")
			} else {
				method := "AppendInt"
				if info&types.IsUnsigned != 0 {
					method = "AppendUint"
				}
				number := g.function(g.p.packages["strconv"].types.Scope().Lookup(method).(*types.Func), nil)
				emit("  dst = %s(dst, %s, 10);", number, value)
			}
			emit("  b = (GoBytes){dst.p,dst.n,dst.c};")
		}
		if isList {
			emit("  }")
			put("]")
			emit("  }")
		}
		emit("  }")
	}
	put("}")
	if array {
		emit("  }")
		put("]")
		emit("  }")
	}
	emit("  return (%s){(%s){b.p,b.n,b.c}, (GoAny){0}};\n}", result, bytes)
	g.code.WriteString(out.String())
	return name
}
