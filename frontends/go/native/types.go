package main

import (
	"fmt"
	"go/token"
	"go/types"
	"reflect"
	"strings"
)

// A ctype is the C form of one Go type. Identical Go types share one ctype, so
// comparing descriptor addresses compares Go types.
type ctype struct {
	go_        types.Type
	name       string
	needs      []*ctype // Types whose definitions must come first.
	body       string
	state      int
	descriptor bool
	boxed      bool // Its methods can be called through an interface.
}

func unsupported(pos token.Pos, format string, args ...any) {
	panic(failure{pos, fmt.Sprintf(format, args...)})
}

func mangle(s string) string {
	var out strings.Builder
	for _, c := range s {
		if c < 128 && (c == '_' || c >= '0' && c <= '9' || c >= 'a' && c <= 'z' || c >= 'A' && c <= 'Z') {
			out.WriteRune(c)
		} else {
			out.WriteByte('_')
		}
	}
	return out.String()
}

var basicNames = map[types.BasicKind]string{
	types.Bool: "bool", types.Int: "int64_t", types.Int8: "int8_t", types.Int16: "int16_t",
	types.Int32: "int32_t", types.Int64: "int64_t", types.Uint: "uint64_t", types.Uint8: "uint8_t",
	types.Uint16: "uint16_t", types.Uint32: "uint32_t", types.Uint64: "uint64_t",
	types.Uintptr: "uint64_t", types.Float32: "float", types.Float64: "double",
	types.String: "GoString", types.UnsafePointer: "void *", types.UntypedBool: "bool",
	types.UntypedInt: "int64_t", types.UntypedRune: "int32_t", types.UntypedFloat: "double",
	types.Complex64: "GoComplex64", types.Complex128: "GoComplex", types.UntypedComplex: "GoComplex",
	types.UntypedString: "GoString", types.UntypedNil: "void *",
}

func under(t types.Type) types.Type { return t.Underlying() }

func isInterface(t types.Type) bool { _, ok := under(t).(*types.Interface); return ok }

func isString(t types.Type) bool {
	b, ok := under(t).(*types.Basic)
	return ok && b.Info()&types.IsString != 0
}

func basicInfo(t types.Type) types.BasicInfo {
	if b, ok := under(t).(*types.Basic); ok {
		return b.Info()
	}
	return 0
}

func pointee(t types.Type) types.Type {
	if p, ok := under(t).(*types.Pointer); ok {
		return p.Elem()
	}
	return nil
}

// record finds or adds the C record of T, which is a struct, array, slice or tuple.
func (g *gen) record(t types.Type) *ctype {
	t = types.Unalias(t)
	if tuple, ok := t.(*types.Tuple); ok {
		t = plain(tuple)
	}
	key := spell(t, long)
	for _, old := range g.records[key] {
		if types.Identical(old.go_, t) {
			return old
		}
	}
	g.serial++
	stem := "T"
	if named, ok := t.(*types.Named); ok {
		stem = mangle(named.Obj().Name())
	}
	r := &ctype{go_: t, name: fmt.Sprintf("%s_%d", stem, g.serial)}
	g.records[key] = append(g.records[key], r)
	g.recordOrder = append(g.recordOrder, r)
	switch u := under(t).(type) {
	case *types.Struct:
		var body strings.Builder
		for i := range u.NumFields() {
			field := u.Field(i)
			if under(field.Type()) == types.Typ[types.Invalid] {
				unsupported(field.Pos(), "cannot determine the type of field %s.%s", t, field.Name())
			}
			fmt.Fprintf(&body, "  %s %s;\n", g.c(field.Type()), fieldName(u, i))
			r.need(g, field.Type())
		}
		if u.NumFields() == 0 {
			body.WriteString("  char none;\n")
		}
		r.body = body.String()
	case *types.Array:
		r.body = fmt.Sprintf("  %s v[%d];\n", g.c(u.Elem()), max(u.Len(), 1))
		r.need(g, u.Elem())
	case *types.Slice:
		r.body = fmt.Sprintf("  %s *p;\n  int64_t n, c;\n", g.c(u.Elem()))
	case *types.Tuple:
		var body strings.Builder
		for i := range u.Len() {
			fmt.Fprintf(&body, "  %s r%d;\n", g.c(u.At(i).Type()), i)
			r.need(g, u.At(i).Type())
		}
		r.body = body.String()
	}
	return r
}

func (r *ctype) need(g *gen, t types.Type) {
	switch under(t).(type) {
	case *types.Struct, *types.Array, *types.Slice:
		r.needs = append(r.needs, g.record(t))
	}
}

func fieldName(s *types.Struct, i int) string {
	return fmt.Sprintf("%s_%d", mangle(s.Field(i).Name()), i)
}

// c names the C type of T.
func (g *gen) c(t types.Type) string {
	switch u := under(t).(type) {
	case *types.Basic:
		if name, ok := basicNames[u.Kind()]; ok {
			return name
		}
		unsupported(token.NoPos, "%s is not supported yet", t)
	case *types.Pointer:
		// Only the recursive edge needs an opaque pointer. Keep the
		// indirection of *T even if the named type T points to itself.
		if _, named := types.Unalias(t).(*types.Named); named {
			seen := map[types.Type]bool{}
			for at := u.Elem(); at != nil && !seen[at]; at = pointee(at) {
				if types.Identical(at, t) {
					return "void *"
				}
				seen[at] = true
			}
		}
		return g.c(u.Elem()) + " *"
	case *types.Struct, *types.Array, *types.Slice:
		return g.record(t).name
	case *types.Map:
		return "GoMap *"
	case *types.Signature:
		return "GoFunc *"
	case *types.Interface:
		return "GoAny"
	case *types.Chan:
		return "GoChan *"
	case *types.Tuple:
		return g.record(u).name
	}
	unsupported(token.NoPos, "type %s is not supported yet", t)
	return ""
}

func (g *gen) result(sig *types.Signature) string {
	switch r := sig.Results(); r.Len() {
	case 0:
		return "void"
	case 1:
		return g.c(r.At(0).Type())
	default:
		return g.c(plain(r))
	}
}

// plain drops result names, which do not take part in the C type.
func plain(t *types.Tuple) *types.Tuple {
	vars := make([]*types.Var, t.Len())
	for i := range vars {
		vars[i] = types.NewVar(token.NoPos, nil, "", t.At(i).Type())
	}
	return types.NewTuple(vars...)
}

func scalar(t types.Type) bool {
	switch u := under(t).(type) {
	case *types.Basic:
		return u.Info()&(types.IsString|types.IsComplex) == 0
	case *types.Pointer, *types.Map, *types.Signature, *types.Chan:
		return true
	}
	return false
}

func (g *gen) zero(t types.Type) string {
	if scalar(t) {
		return "0"
	}
	return "(" + g.c(t) + "){0}"
}

const (
	kindBool = iota + 1
	kindInt
	kindUint
	kindFloat32
	kindFloat64
	kindString
	kindPointer
	kindStruct
	kindArray
	kindSlice
	kindMap
	kindFunc
	kindInterface
	kindUnsafe
	kindChan
	kindComplex
)

// descriptor names the runtime description of T.
func (g *gen) descriptor(t types.Type) string {
	t = types.Unalias(t)
	key := spell(t, long)
	for _, old := range g.descriptors[key] {
		if types.Identical(old.go_, t) {
			return "(&" + old.name + ")"
		}
	}
	d := &ctype{go_: t, name: fmt.Sprintf("D%d", len(g.descriptorOrder))}
	g.descriptors[key] = append(g.descriptors[key], d)
	g.descriptorOrder = append(g.descriptorOrder, d)
	return "(&" + d.name + ")"
}

// box marks T as stored in an interface, so its methods can be called there.
func (g *gen) box(t types.Type) string {
	name := g.descriptor(t)
	for _, d := range g.descriptors[spell(t, long)] {
		if types.Identical(d.go_, t) {
			d.boxed = true
		}
	}
	return name
}

func quote(s string) string {
	var out strings.Builder
	out.WriteByte('"')
	for i := range len(s) {
		switch c := s[i]; {
		case c == '"' || c == '\\':
			out.WriteByte('\\')
			out.WriteByte(c)
		case c >= 32 && c < 127 && c != '?':
			out.WriteByte(c)
		default:
			fmt.Fprintf(&out, "\\%03o", c)
		}
	}
	out.WriteByte('"')
	return out.String()
}

// text is a C initializer for a string.
func text(s string) string {
	return fmt.Sprintf("{(const uint8_t *)%s, %d}", quote(s), len(s))
}

func signature(m types.Object) string {
	sig := m.Type().(*types.Signature)
	return spell(sig, long)
}

func basicKind(u *types.Basic) int {
	info := u.Info()
	switch {
	case u.Kind() == types.UnsafePointer:
		return kindUnsafe
	case info&types.IsBoolean != 0:
		return kindBool
	case info&types.IsString != 0:
		return kindString
	case info&types.IsComplex != 0:
		return kindComplex
	case info&types.IsUnsigned != 0:
		return kindUint
	case info&types.IsInteger != 0:
		return kindInt
	case u.Kind() == types.Float32:
		return kindFloat32
	}
	return kindFloat64
}

// related adds the descriptions that D's own description refers to. A value
// reached through reflection can be stored in an interface.
func (g *gen) related(d *ctype) {
	add := func(t types.Type) { g.boxIf(t, d.boxed) }
	switch u := under(d.go_).(type) {
	case *types.Pointer:
		add(u.Elem())
	case *types.Struct:
		for i := range u.NumFields() {
			add(u.Field(i).Type())
		}
	case *types.Array:
		add(u.Elem())
	case *types.Slice:
		add(u.Elem())
	case *types.Chan:
		add(u.Elem())
	case *types.Map:
		add(u.Key())
		add(u.Elem())
	case *types.Signature:
		for _, list := range []*types.Tuple{u.Params(), u.Results()} {
			for i := range list.Len() {
				add(list.At(i).Type())
			}
		}
	}
	if named, ok := d.go_.(*types.Named); ok && d.boxed && !isInterface(d.go_) && named.NumMethods() > 0 {
		add(types.NewPointer(d.go_))
	}
}

func (g *gen) boxIf(t types.Type, boxed bool) {
	if boxed {
		g.box(t)
	} else {
		g.descriptor(t)
	}
}

// The runtime groups the integer widths together for hashing and equality.
// Record their precise reflection kinds when emitting the descriptor, while
// the underlying Go types are available. This also distinguishes int and
// int64 on 64-bit targets without overloading the length field.
var basicReflection = [...]reflect.Kind{
	types.Bool: reflect.Bool, types.Int: reflect.Int, types.Int8: reflect.Int8,
	types.Int16: reflect.Int16, types.Int32: reflect.Int32, types.Int64: reflect.Int64,
	types.Uint: reflect.Uint, types.Uint8: reflect.Uint8, types.Uint16: reflect.Uint16,
	types.Uint32: reflect.Uint32, types.Uint64: reflect.Uint64, types.Uintptr: reflect.Uintptr,
	types.Float32: reflect.Float32, types.Float64: reflect.Float64, types.Complex64: reflect.Complex64,
	types.Complex128: reflect.Complex128, types.String: reflect.String, types.UnsafePointer: reflect.UnsafePointer,
}

var compositeReflection = [...]reflect.Kind{
	kindPointer: reflect.Pointer, kindStruct: reflect.Struct, kindArray: reflect.Array,
	kindSlice: reflect.Slice, kindMap: reflect.Map, kindFunc: reflect.Func,
	kindInterface: reflect.Interface, kindChan: reflect.Chan,
}

// describe writes the runtime descriptions after every type is known.
func (g *gen) describe(out *strings.Builder) {
	var bodies strings.Builder
	total := len(g.descriptorOrder)
	for i := range total {
		d := g.descriptorOrder[i]
		t := types.Unalias(d.go_)
		n := d.name[1:]
		kind, elem, key, length, fields, count := 0, "0", "0", int64(0), "0", 0
		params, ins, outs, variadic := "0", 0, 0, 0
		switch u := under(t).(type) {
		case *types.Basic:
			kind = basicKind(u)
		case *types.Pointer:
			kind, elem = kindPointer, g.descriptor(u.Elem())
		case *types.Struct:
			kind, count = kindStruct, u.NumFields()
			if count > 0 {
				fields = "F" + n
				fmt.Fprintf(&bodies, "static const GoField %s[] = {\n", fields)
				for j := range count {
					v, embedded, home := u.Field(j), 0, ""
					if v.Embedded() {
						embedded = 1
					}
					if !v.Exported() && v.Pkg() != nil {
						home = v.Pkg().Path()
					}
					fmt.Fprintf(&bodies, "  {%s, %s, %s, %s, offsetof(%s, %s), %d},\n", text(v.Name()), text(u.Tag(j)), text(home),
						g.descriptor(v.Type()), g.c(t), fieldName(u, j), embedded)
				}
				bodies.WriteString("};\n")
			}
		case *types.Array:
			kind, elem, length = kindArray, g.descriptor(u.Elem()), u.Len()
		case *types.Slice:
			kind, elem = kindSlice, g.descriptor(u.Elem())
		case *types.Map:
			kind, elem, key = kindMap, g.descriptor(u.Elem()), g.descriptor(u.Key())
		case *types.Signature:
			kind, ins, outs = kindFunc, u.Params().Len(), u.Results().Len()
			if u.Variadic() {
				variadic = 1
			}
			if ins+outs > 0 {
				params = "P" + n
				fmt.Fprintf(&bodies, "static const GoType *const %s[] = {", params)
				for _, list := range []*types.Tuple{u.Params(), u.Results()} {
					for j := range list.Len() {
						fmt.Fprintf(&bodies, "%s, ", g.descriptor(list.At(j).Type()))
					}
				}
				bodies.WriteString("};\n")
			}
		case *types.Chan:
			kind, elem, length = kindChan, g.descriptor(u.Elem()), int64(u.Dir())
		case *types.Interface:
			kind = kindInterface
		}
		var reflected reflect.Kind
		if b, ok := under(t).(*types.Basic); ok {
			base := types.Default(b).(*types.Basic)
			if int(base.Kind()) < len(basicReflection) {
				reflected = basicReflection[base.Kind()]
			}
		} else {
			reflected = compositeReflection[kind]
		}
		methods, listed := "0", 0
		if u, ok := under(t).(*types.Interface); ok {
			if listed = u.NumMethods(); listed > 0 {
				methods = "M" + n
				fmt.Fprintf(&bodies, "static const GoMethod %s[] = {\n", methods)
				for j := range listed {
					fmt.Fprintf(&bodies, "  {%s, %s, 0%s},\n", text(methodName(u.Method(j))), text(signature(u.Method(j))), g.reflected[wrapperKey{d, methodName(u.Method(j))}])
				}
				bodies.WriteString("};\n")
			}
		} else if d.boxed {
			set := types.NewMethodSet(t)
			if listed = set.Len(); listed > 0 {
				methods = "M" + n
				fmt.Fprintf(&bodies, "static const GoMethod %s[] = {\n", methods)
				for j := range listed {
					chosen := set.At(j).Obj()
					body := g.wrappers[wrapperKey{d, methodName(chosen)}]
					if body == "" {
						body = "0"
					} else {
						body = "K_" + body
					}
					fmt.Fprintf(&bodies, "  {%s, %s, %s%s},\n", text(methodName(chosen)), text(signature(chosen)), body, g.reflected[wrapperKey{d, methodName(chosen)}])
				}
				bodies.WriteString("};\n")
			}
		}
		bare, home := "", ""
		switch v := t.(type) {
		case *types.Named:
			bare = spell(t, func(*types.Package) string { return "" })
			if v.Obj().Pkg() != nil {
				home = v.Obj().Pkg().Path()
			}
		case *types.Basic:
			bare = spell(v, long)
			if v.Kind() == types.UnsafePointer {
				bare, home = "Pointer", "unsafe"
			}
		}
		pointer := "0"
		for _, p := range g.descriptors[spell(types.NewPointer(t), long)] {
			if types.Identical(p.go_, types.NewPointer(t)) {
				pointer = "&" + p.name
			}
		}
		fmt.Fprintf(&bodies, "static const GoType %s = {%s, %s, %s, %d, %d, sizeof(%s), %s, %s, %d, %s, %d, %s, %d, %s, %s, %d, %d, %d};\n", d.name,
			text(spell(t, short)), text(bare), text(home), kind, reflected, g.c(t), elem, key, length, fields, count, methods, listed,
			pointer, params, ins, outs, variadic)
	}
	if len(g.descriptorOrder) != total {
		panic("a type description was added too late")
	}
	for _, d := range g.descriptorOrder {
		fmt.Fprintf(out, "static const GoType %s;\n", d.name)
	}
	out.WriteString(bodies.String())
}

func methodName(m types.Object) string {
	if m.Exported() || m.Pkg() == nil {
		return m.Name()
	}
	return m.Pkg().Path() + "." + m.Name()
}

func (g *gen) define(out *strings.Builder, r *ctype) {
	if r.state == 2 {
		return
	}
	if r.state == 1 {
		unsupported(token.NoPos, "recursive type %s", r.go_)
	}
	r.state = 1
	for _, n := range r.needs {
		g.define(out, n)
	}
	r.state = 2
	fmt.Fprintf(out, "struct %s {\n%s};\n", r.name, r.body)
}

// subst replaces type parameters inside T.
func subst(t types.Type, with map[*types.TypeParam]types.Type) types.Type {
	if len(with) == 0 || t == nil {
		return t
	}
	list := func(tuple *types.Tuple) *types.Tuple {
		vars := make([]*types.Var, tuple.Len())
		for i := range vars {
			v := tuple.At(i)
			vars[i] = types.NewVar(v.Pos(), v.Pkg(), v.Name(), subst(v.Type(), with))
		}
		return types.NewTuple(vars...)
	}
	switch u := t.(type) {
	case *types.Alias:
		return subst(types.Unalias(u), with)
	case *types.TypeParam:
		if to := with[u]; to != nil {
			return to
		}
	case *types.Pointer:
		return types.NewPointer(subst(u.Elem(), with))
	case *types.Slice:
		return types.NewSlice(subst(u.Elem(), with))
	case *types.Array:
		return types.NewArray(subst(u.Elem(), with), u.Len())
	case *types.Map:
		return types.NewMap(subst(u.Key(), with), subst(u.Elem(), with))
	case *types.Chan:
		return types.NewChan(u.Dir(), subst(u.Elem(), with))
	case *types.Tuple:
		return list(u)
	case *types.Signature:
		return types.NewSignatureType(nil, nil, nil, list(u.Params()), list(u.Results()), u.Variadic())
	case *types.Struct:
		fields, tags := make([]*types.Var, u.NumFields()), make([]string, u.NumFields())
		for i := range fields {
			v := u.Field(i)
			fields[i] = types.NewField(v.Pos(), v.Pkg(), v.Name(), subst(v.Type(), with), v.Embedded())
			tags[i] = u.Tag(i)
		}
		return types.NewStruct(fields, tags)
	case *types.Interface:
		methods := make([]*types.Func, u.NumExplicitMethods())
		for i := range methods {
			m := u.ExplicitMethod(i)
			methods[i] = types.NewFunc(m.Pos(), m.Pkg(), m.Name(), subst(m.Type(), with).(*types.Signature))
		}
		embedded := make([]types.Type, u.NumEmbeddeds())
		for i := range embedded {
			embedded[i] = subst(u.EmbeddedType(i), with)
		}
		return types.NewInterfaceType(methods, embedded).Complete()
	case *types.Named:
		if args := u.TypeArgs(); args.Len() > 0 {
			next := make([]types.Type, args.Len())
			for i := range next {
				next[i] = subst(args.At(i), with)
			}
			made, err := types.Instantiate(nil, u.Origin(), next, false)
			if err != nil {
				unsupported(token.NoPos, "%v", err)
			}
			return made
		}
	}
	return t
}
