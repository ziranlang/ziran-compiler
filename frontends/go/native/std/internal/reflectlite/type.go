// Package reflectlite holds the whole reflection implementation. Package
// reflect gives its declarations their public names.
package reflectlite

import "unsafe"

type Kind uint

const (
	Invalid Kind = iota
	Bool
	Int
	Int8
	Int16
	Int32
	Int64
	Uint
	Uint8
	Uint16
	Uint32
	Uint64
	Uintptr
	Float32
	Float64
	Complex64
	Complex128
	Array
	Chan
	Func
	Interface
	Map
	Pointer
	Slice
	String
	Struct
	UnsafePointer
)

const Ptr = Pointer

var kindNames = [...]string{"invalid", "bool", "int", "int8", "int16", "int32", "int64", "uint", "uint8", "uint16",
	"uint32", "uint64", "uintptr", "float32", "float64", "complex64", "complex128", "array", "chan", "func", "interface",
	"map", "ptr", "slice", "string", "struct", "unsafe.Pointer"}

func (k Kind) String() string { return kindNames[k] }

type ChanDir int

const (
	RecvDir ChanDir = 1 << iota
	SendDir
	BothDir = RecvDir | SendDir
)

// These layouts mirror GoType, GoField and GoMethod in runtime.h.
type rtype struct {
	name, bare, home string
	kind             int
	size             int
	elem, key        *rtype
	length           int
	fields           *field
	count            int
	methods          *method
	methodCount      int
	pointer          *rtype
	params           **rtype
	ins, outs, dots  int
}

type field struct {
	name, tag, home string
	t               *rtype
	offset          int
	embedded        int
}

type method struct {
	name, signature string
	code            unsafe.Pointer
}

func describe(v any) unsafe.Pointer
func dataOf(v any) unsafe.Pointer
func join(t, p unsafe.Pointer) any
func allocate(n int) unsafe.Pointer
func move(to, from unsafe.Pointer, n int)
func equal(t, a, b unsafe.Pointer) bool
func implements(t, u unsafe.Pointer) bool
func grow(s unsafe.Pointer, more, size int)
func mapNew(k, e unsafe.Pointer, n int) unsafe.Pointer
func mapLen(m unsafe.Pointer) int
func mapFind(m, k unsafe.Pointer) unsafe.Pointer
func mapPut(m, k unsafe.Pointer) unsafe.Pointer
func mapDelete(m, k unsafe.Pointer)
func mapNext(m unsafe.Pointer, i int) int
func mapKey(m unsafe.Pointer, i int) unsafe.Pointer
func mapValue(m unsafe.Pointer, i int) unsafe.Pointer

type Type interface {
	Align() int
	FieldAlign() int
	Method(int) Method
	MethodByName(string) (Method, bool)
	NumMethod() int
	Name() string
	PkgPath() string
	Size() uintptr
	String() string
	Kind() Kind
	Implements(u Type) bool
	AssignableTo(u Type) bool
	ConvertibleTo(u Type) bool
	Comparable() bool
	Bits() int
	ChanDir() ChanDir
	IsVariadic() bool
	Elem() Type
	Field(i int) StructField
	FieldByIndex(index []int) StructField
	FieldByName(name string) (StructField, bool)
	In(i int) Type
	Key() Type
	Len() int
	NumField() int
	NumIn() int
	NumOut() int
	Out(i int) Type
	common() *rtype
}

type Method struct {
	Name    string
	PkgPath string
	Type    Type
	Func    Value
	Index   int
}

func (m Method) IsExported() bool { return m.PkgPath == "" }

type StructField struct {
	Name      string
	PkgPath   string
	Type      Type
	Tag       StructTag
	Offset    uintptr
	Index     []int
	Anonymous bool
}

func (f StructField) IsExported() bool { return f.PkgPath == "" }

type StructTag string

func (tag StructTag) Get(key string) string { v, _ := tag.Lookup(key); return v }

func (tag StructTag) Lookup(key string) (string, bool) {
	for tag != "" {
		i := 0
		for i < len(tag) && tag[i] == ' ' {
			i++
		}
		tag = tag[i:]
		i = 0
		for i < len(tag) && tag[i] > ' ' && tag[i] != ':' && tag[i] != '"' && tag[i] != 0x7f {
			i++
		}
		if i == 0 || i+1 >= len(tag) || tag[i] != ':' || tag[i+1] != '"' {
			break
		}
		name := string(tag[:i])
		tag = tag[i+1:]
		var value []byte
		for i = 1; i < len(tag) && tag[i] != '"'; i++ {
			if tag[i] == '\\' && i+1 < len(tag) {
				i++
				switch tag[i] {
				case 'n':
					value = append(value, '\n')
					continue
				case 't':
					value = append(value, '\t')
					continue
				}
			}
			value = append(value, tag[i])
		}
		if i >= len(tag) {
			break
		}
		tag = tag[i+1:]
		if key == name {
			return string(value), true
		}
	}
	return "", false
}

func at[T any](p *T, i int) *T {
	var one T
	return (*T)(unsafe.Add(unsafe.Pointer(p), i*int(unsafe.Sizeof(one))))
}

func toType(t *rtype) Type {
	if t == nil {
		return nil
	}
	return t
}

func TypeOf(v any) Type { return toType((*rtype)(describe(v))) }

func TypeFor[T any]() Type { return toType((*rtype)(describe((*T)(nil))).elem) }

func (t *rtype) common() *rtype  { return t }
func (t *rtype) String() string  { return t.name }
func (t *rtype) Name() string    { return t.bare }
func (t *rtype) PkgPath() string { return t.home }
func (t *rtype) Size() uintptr   { return uintptr(t.size) }
func (t *rtype) Bits() int       { return t.size * 8 }

func (t *rtype) Align() int {
	switch t.kind {
	case 6, 7, 10, 11, 12, 13, 14, 15:
		return 8
	case 8:
		n := 1
		for i := range t.count {
			n = max(n, at(t.fields, i).t.Align())
		}
		return n
	}
	if t.kind == 9 {
		return t.elem.Align()
	}
	return t.size
}

func (t *rtype) FieldAlign() int { return t.Align() }

func (t *rtype) Kind() Kind {
	switch t.kind {
	case 1:
		return Bool
	case 2, 3:
		k := Int
		if t.kind == 3 {
			k = Uint
		}
		switch t.size {
		case 1:
			return k + 1
		case 2:
			return k + 2
		case 4:
			return k + 3
		}
		// Named types keep the name of int64 or uint64 only in the text of
		// their declaration, which the compiler records as the length.
		if t.length == 64 {
			return k + 4
		}
		if t.length == 1 {
			return Uintptr
		}
		return k
	case 4:
		return Float32
	case 5:
		return Float64
	case 6:
		return String
	case 7:
		return Pointer
	case 8:
		return Struct
	case 9:
		return Array
	case 10:
		return Slice
	case 11:
		return Map
	case 12:
		return Func
	case 13:
		return Interface
	case 14:
		return UnsafePointer
	case 16:
		if t.size == 8 {
			return Complex64
		}
		return Complex128
	case 15:
		return Chan
	}
	return Invalid
}

func (t *rtype) Elem() Type {
	if t.elem == nil {
		panic("reflect: Elem of invalid type " + t.name)
	}
	return t.elem
}

func (t *rtype) Key() Type {
	if t.key == nil {
		panic("reflect: Key of non-map type " + t.name)
	}
	return t.key
}

func (t *rtype) Len() int         { return t.length }
func (t *rtype) ChanDir() ChanDir { return [...]ChanDir{BothDir, SendDir, RecvDir}[t.length] }
func (t *rtype) IsVariadic() bool { return t.dots != 0 }
func (t *rtype) NumIn() int       { return t.ins }
func (t *rtype) NumOut() int      { return t.outs }
func (t *rtype) In(i int) Type    { return *at(t.params, i) }
func (t *rtype) Out(i int) Type   { return *at(t.params, t.ins+i) }

func (t *rtype) NumField() int {
	if t.Kind() != Struct {
		panic("reflect: NumField of non-struct type " + t.name)
	}
	return t.count
}

func (t *rtype) Field(i int) StructField {
	if t.Kind() != Struct || uint(i) >= uint(t.count) {
		panic("reflect: Field index out of bounds")
	}
	f := at(t.fields, i)
	return StructField{f.name, f.home, f.t, StructTag(f.tag), uintptr(f.offset), []int{i}, f.embedded != 0}
}

func (t *rtype) FieldByIndex(index []int) StructField {
	var f StructField
	var of Type = t
	for i, x := range index {
		if i > 0 && of.Kind() == Pointer {
			of = of.Elem()
		}
		f = of.Field(x)
		of = f.Type
	}
	f.Index = index
	return f
}

func (t *rtype) FieldByName(name string) (StructField, bool) {
	type step struct {
		t    *rtype
		path []int
	}
	seen := map[*rtype]bool{}
	for level := []step{{t, nil}}; len(level) > 0; {
		var next []step
		var found StructField
		hits := 0
		for _, s := range level {
			if seen[s.t] {
				continue
			}
			seen[s.t] = true
			for i := range s.t.count {
				f := at(s.t.fields, i)
				path := append(append([]int(nil), s.path...), i)
				if f.name == name {
					hits++
					found = s.t.Field(i)
					found.Index = path
				} else if f.embedded != 0 {
					inner := f.t
					if inner.Kind() == Pointer {
						inner = inner.elem
					}
					if inner.Kind() == Struct {
						next = append(next, step{inner, path})
					}
				}
			}
		}
		if hits > 0 {
			return found, hits == 1
		}
		level = next
	}
	return StructField{}, false
}

func exported(name string) bool {
	for i := 0; i < len(name); i++ {
		if name[i] == '.' {
			return false
		}
	}
	return name != ""
}

func (t *rtype) exportedMethod(i int) *method {
	for j := range t.methodCount {
		if m := at(t.methods, j); exported(m.name) {
			if i == 0 {
				return m
			}
			i--
		}
	}
	return nil
}

func (t *rtype) NumMethod() int {
	if t.Kind() == Interface {
		return t.methodCount
	}
	n := 0
	for t.exportedMethod(n) != nil {
		n++
	}
	return n
}

func (t *rtype) Method(i int) Method {
	m := t.exportedMethod(i)
	if m == nil {
		panic("reflect: Method index out of range")
	}
	return Method{Name: m.name, Index: i}
}

func (t *rtype) MethodByName(name string) (Method, bool) {
	for i := 0; ; i++ {
		m := t.exportedMethod(i)
		if m == nil {
			return Method{}, false
		}
		if m.name == name {
			return Method{Name: name, Index: i}, true
		}
	}
}

func (t *rtype) Implements(u Type) bool {
	if u.Kind() != Interface {
		panic("reflect: non-interface type passed to Type.Implements")
	}
	return implements(unsafe.Pointer(t), unsafe.Pointer(u.common()))
}

// alike reports whether T and U have the same underlying type.
func alike(t, u *rtype) bool {
	if t == u {
		return true
	}
	if t.Kind() != u.Kind() || t.size != u.size || t.length != u.length && t.kind >= 8 {
		return false
	}
	switch t.Kind() {
	case Pointer, Slice, Array, Chan:
		return t.elem == u.elem
	case Map:
		return t.elem == u.elem && t.key == u.key
	case Struct:
		if t.count != u.count {
			return false
		}
		for i := range t.count {
			a, b := at(t.fields, i), at(u.fields, i)
			if a.name != b.name || a.t != b.t || a.embedded != b.embedded || a.home != b.home {
				return false
			}
		}
		return true
	case Func, Interface:
		return t.name == u.name
	}
	return true
}

func (t *rtype) AssignableTo(u Type) bool {
	to := u.common()
	if t == to {
		return true
	}
	if to.Kind() == Interface {
		return t.Implements(u)
	}
	return (t.bare == "" || to.bare == "") && alike(t, to)
}

func numeric(k Kind) bool { return k >= Int && k <= Float64 }

func bytesOrRunes(t *rtype) bool {
	return t.Kind() == Slice && (t.elem.Kind() == Uint8 || t.elem.Kind() == Int32)
}

func (t *rtype) ConvertibleTo(u Type) bool {
	to := u.common()
	a, b := t.Kind(), to.Kind()
	return t.AssignableTo(u) || alike(t, to) || numeric(a) && numeric(b) ||
		b == String && (a >= Int && a <= Uintptr || bytesOrRunes(t)) || a == String && bytesOrRunes(to)
}

func (t *rtype) Comparable() bool {
	switch t.Kind() {
	case Slice, Map, Func:
		return false
	case Array:
		return t.elem.Comparable()
	case Struct:
		for i := range t.count {
			if !at(t.fields, i).t.Comparable() {
				return false
			}
		}
	}
	return true
}

type madeKey struct {
	kind Kind
	a, b *rtype
	n    int
}

// made keeps the types that the program itself does not spell out.
var made = map[madeKey]*rtype{}

func makeType(key madeKey, t *rtype) *rtype {
	if old := made[key]; old != nil {
		return old
	}
	made[key] = t
	return t
}

func (t *rtype) pointerTo() *rtype {
	if t.pointer != nil {
		return t.pointer
	}
	return makeType(madeKey{Pointer, t, nil, 0}, &rtype{name: "*" + t.name, kind: 7, size: 8, elem: t})
}

func PointerTo(t Type) Type { return t.common().pointerTo() }

func PtrTo(t Type) Type { return PointerTo(t) }

func SliceOf(t Type) Type {
	e := t.common()
	return makeType(madeKey{Slice, e, nil, 0}, &rtype{name: "[]" + e.name, kind: 10, size: 24, elem: e})
}

func MapOf(k, e Type) Type {
	a, b := k.common(), e.common()
	return makeType(madeKey{Map, a, b, 0}, &rtype{name: "map[" + a.name + "]" + b.name, kind: 11, size: 8, elem: b, key: a})
}
