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
	decode := fn.Name() == "Unmarshal"
	if decode {
		ptr, ok := types.Unalias(t).(*types.Pointer)
		if !ok {
			return original
		}
		t = ptr.Elem()
	} else if fn.Name() != "Marshal" {
		return original
	}
	elem := t
	list, array := types.Unalias(t).(*types.Slice)
	if decode && !array {
		return original
	}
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
	if decode {
		g.jsonDecoder(name, original, bytes, g.c(t), g.c(elem), fields)
		return name
	}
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

// The same scanner proves eligibility and fills a fresh slice. Only a nil
// destination slice can be specialized: Go reuses existing slice elements,
// including unexported fields and backing arrays. General JSON syntax and
// errors remain the responsibility of the original Go Unmarshal function.
func (g *gen) jsonDecoder(name, original, bytes, list, elem string, fields []jsonField) {
	head := fmt.Sprintf("static GoAny %s(%s data, GoAny dest)", name, bytes)
	fmt.Fprintf(&g.prototypes, "%s;\n", head)
	var out strings.Builder
	emit := func(format string, a ...any) { fmt.Fprintf(&out, format+"\n", a...) }
	emit("static int64_t %s_scan(GoJSON s, %s *out, int64_t limit) {", name, elem)
	emit(`  if (!go_json_byte(&s, '[')) return -1;
  int64_t count = 0;
  if (!go_json_byte(&s, ']')) {
  do {
  if (out) GO_BOUND(count, limit);`)
	for i, field := range fields {
		start := ","
		if i == 0 {
			start = "{"
		}
		literal := start + field.key
		emit("  if (!go_json_literal(&s, %s, %d)) return -1;", quote(literal), len(literal))
		emit("  {")
		typ := field.typ
		dst := "out[count]." + field.member
		seq, isList := under(typ).(*types.Slice)
		if isList {
			typ = seq.Elem()
			emit("  if (!go_json_literal(&s, \"null\", 4)) {")
			emit("  if (!go_json_byte(&s, '[')) return -1;")
			emit("  %s *a = out ? &%s : NULL;", g.c(field.typ), dst)
			emit(`  if (go_json_byte(&s, ']')) {
    if (a) a->p = go_new(0);
  } else {
  do {
    if (a && a->n == a->c) {
      GoSlice more = go_grown((GoSlice){a->p,a->n,a->c}, 1, sizeof(*a->p), false);
      a->p = more.p;
      a->c = more.c;
    }`)
			dst = "a->p[a->n]"
		}
		info := basicInfo(typ)
		switch {
		case info&types.IsString != 0:
			emit("  if (!go_json_string(&s, out ? &%s : NULL)) return -1;", dst)
		case info&types.IsBoolean != 0:
			emit(`  bool value = go_json_literal(&s, "true", 4);
  if (!value && !go_json_literal(&s, "false", 5)) return -1;`)
			emit("  if (out) %s = value;", dst)
		default:
			sign := info&types.IsUnsigned == 0
			bits := sizes.Sizeof(typ) * 8
			if sign {
				bits--
			}
			emit("  uint64_t value;")
			emit("  if (!go_json_integer(&s, %t, UINT64_C(%d), &value)) return -1;", sign, uint64(1)<<bits-1)
			emit("  if (out) %s = (%s)value;", dst, g.c(typ))
		}
		if isList {
			emit(`  if (a) a->n++;
  } while (go_json_byte(&s, ','));
  if (!go_json_byte(&s, ']')) return -1;
  }
  }`)
		}
		emit("  }")
	}
	emit(`  if (!go_json_byte(&s, '}')) return -1;
  count++;
  } while (go_json_byte(&s, ','));
  if (!go_json_byte(&s, ']')) return -1;
  }
  return s.n ? -1 : count;
}`)
	emit("%s {", head)
	emit("  %s *dst = dest.data;", list)
	emit("  GoJSON s = {data.p, data.n};")
	emit("  int64_t count = dst && !dst->p ? %s_scan(s, NULL, 0) : -1;", name)
	emit("  if (count < 0) return %s(data, dest);", original)
	emit("  GO_MAKE(count, count, sizeof(%s));", elem)
	emit("  %s *items = go_new(count * (int64_t)sizeof(*items));", elem)
	emit(`  if (%s_scan(s, items, count) != count) go_panic_text("JSON input changed during decoding");`, name)
	emit("  *dst = (%s){items, count, count};", list)
	emit("  return (GoAny){0};\n}")
	g.code.WriteString(out.String())
}
