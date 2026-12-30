package reflectlite

import "unsafe"

type flag uint8

const (
	canAddress    flag = 1 << iota
	hidden             // Reached through an unexported field.
	directPointer      // p holds a pointer value, not the address of a variable.
)

// An addressable Value always refers to its storage. A pointer obtained
// from an interface, Addr or NewAt can live directly in p.
type Value struct {
	t *rtype
	p unsafe.Pointer
	f flag
}

type ValueError struct {
	Method string
	Kind   Kind
}

func (e *ValueError) Error() string {
	if e.Kind == 0 {
		return "reflect: call of " + e.Method + " on zero Value"
	}
	return "reflect: call of " + e.Method + " on " + e.Kind.String() + " Value"
}

func (v Value) wrong(method string) { panic(&ValueError{"reflect.Value." + method, v.Kind()}) }

func ValueOf(i any) Value {
	t := (*rtype)(describe(i))
	if t == nil {
		return Value{}
	}
	p := dataOf(i)
	if t.kind == 7 {
		return Value{t, p, directPointer}
	}
	return Value{t, p, 0}
}

func (v Value) IsValid() bool { return v.t != nil }

func (v Value) Kind() Kind {
	if v.t == nil {
		return Invalid
	}
	return v.t.Kind()
}

func (v Value) Type() Type {
	if v.t == nil {
		v.wrong("Type")
	}
	return v.t
}

func (v Value) word() unsafe.Pointer {
	if v.f&directPointer != 0 {
		return v.p
	}
	return *(*unsafe.Pointer)(v.p)
}

// Map keys are passed to the runtime by address.
func (v Value) keyData() unsafe.Pointer {
	if v.f&directPointer != 0 {
		held := new(unsafe.Pointer)
		*held = v.p
		return unsafe.Pointer(held)
	}
	return v.p
}

func (v Value) store(dst unsafe.Pointer) {
	if v.f&directPointer != 0 {
		*(*unsafe.Pointer)(dst) = v.p
		return
	}
	move(dst, v.p, v.t.size)
}

func (v Value) CanInterface() bool { return v.f&hidden == 0 }
func (v Value) CanAddr() bool      { return v.f&canAddress != 0 }
func (v Value) CanSet() bool       { return v.f&(canAddress|hidden) == canAddress }

func (v Value) Interface() any {
	if v.t == nil {
		v.wrong("Interface")
	}
	if v.f&hidden != 0 {
		panic("reflect.Value.Interface: cannot return value obtained from unexported field or method")
	}
	return v.boxed()
}

func (v Value) boxed() any {
	switch v.t.kind {
	case 13:
		return *(*any)(v.p)
	case 7:
		return join(unsafe.Pointer(v.t), v.word())
	}
	p := allocate(v.t.size)
	move(p, v.p, v.t.size)
	return join(unsafe.Pointer(v.t), p)
}

func (v Value) Addr() Value {
	if v.f&canAddress == 0 {
		panic("reflect.Value.Addr of unaddressable value")
	}
	return Value{v.t.pointerTo(), v.p, directPointer | v.f&hidden}
}

func (v Value) UnsafeAddr() uintptr { return uintptr(v.p) }

func (v Value) Elem() Value {
	switch v.Kind() {
	case Pointer:
		p := v.word()
		if p == nil {
			return Value{}
		}
		return Value{v.t.elem, p, canAddress | v.f&hidden}
	case Interface:
		inner := ValueOf(*(*any)(v.p))
		inner.f |= v.f & hidden
		return inner
	}
	v.wrong("Elem")
	return Value{}
}

func Indirect(v Value) Value {
	if v.Kind() != Pointer {
		return v
	}
	return v.Elem()
}

func (v Value) IsNil() bool {
	switch v.Kind() {
	case Pointer, Map, Func, Chan, UnsafePointer, Slice, Interface:
		return v.word() == nil
	}
	v.wrong("IsNil")
	return false
}

func (v Value) IsZero() bool {
	switch v.Kind() {
	case Invalid:
		v.wrong("IsZero")
	case Float32, Float64:
		// Negative zero is not the zero value.
		if v.t.size == 4 {
			return *(*uint32)(v.p) == 0
		}
		return *(*uint64)(v.p) == 0
	case String:
		return v.Len() == 0
	case Pointer, Map, Func, Chan, UnsafePointer, Slice, Interface:
		return v.word() == nil
	case Array:
		for i := range v.t.length {
			if !v.Index(i).IsZero() {
				return false
			}
		}
		return true
	case Struct:
		for i := range v.t.count {
			if !v.Field(i).IsZero() {
				return false
			}
		}
		return true
	case Bool:
		return !v.Bool()
	case Complex64, Complex128:
		return v.Complex() == 0
	}
	if v.t.kind == 2 {
		return v.Int() == 0
	}
	return v.Uint() == 0
}

func (v Value) Bool() bool {
	if v.Kind() != Bool {
		v.wrong("Bool")
	}
	return *(*bool)(v.p)
}

func (v Value) CanInt() bool   { return v.t != nil && v.t.kind == 2 }
func (v Value) CanUint() bool  { return v.t != nil && v.t.kind == 3 }
func (v Value) CanFloat() bool { return v.t != nil && (v.t.kind == 4 || v.t.kind == 5) }

func (v Value) Int() int64 {
	if !v.CanInt() {
		v.wrong("Int")
	}
	switch v.t.size {
	case 1:
		return int64(*(*int8)(v.p))
	case 2:
		return int64(*(*int16)(v.p))
	case 4:
		return int64(*(*int32)(v.p))
	}
	return *(*int64)(v.p)
}

func (v Value) Uint() uint64 {
	if !v.CanUint() {
		v.wrong("Uint")
	}
	switch v.t.size {
	case 1:
		return uint64(*(*uint8)(v.p))
	case 2:
		return uint64(*(*uint16)(v.p))
	case 4:
		return uint64(*(*uint32)(v.p))
	}
	return *(*uint64)(v.p)
}

func (v Value) Float() float64 {
	if !v.CanFloat() {
		v.wrong("Float")
	}
	if v.t.size == 4 {
		return float64(*(*float32)(v.p))
	}
	return *(*float64)(v.p)
}

func (v Value) String() string {
	switch v.Kind() {
	case Invalid:
		return "<invalid Value>"
	case String:
		return *(*string)(v.p)
	}
	return "<" + v.t.name + " Value>"
}

func (v Value) Bytes() []byte {
	switch {
	case v.Kind() == Slice && v.t.elem.Kind() == Uint8:
		return *(*[]byte)(v.p)
	case v.Kind() == Array && v.t.elem.Kind() == Uint8 && v.CanAddr():
		return unsafe.Slice((*byte)(v.p), v.t.length)
	}
	v.wrong("Bytes")
	return nil
}

func (v Value) header() *[]byte { return (*[]byte)(v.p) }

func (v Value) Len() int {
	switch v.Kind() {
	case Slice:
		return len(*v.header())
	case String:
		return len(*(*string)(v.p))
	case Array:
		return v.t.length
	case Map:
		return mapLen(v.word())
	case Pointer:
		if v.t.elem.Kind() == Array {
			return v.t.elem.length
		}
	}
	v.wrong("Len")
	return 0
}

func (v Value) Cap() int {
	switch v.Kind() {
	case Slice:
		return cap(*v.header())
	case Array:
		return v.t.length
	}
	v.wrong("Cap")
	return 0
}

func (v Value) Index(i int) Value {
	switch v.Kind() {
	case Slice:
		if uint(i) >= uint(v.Len()) {
			panic("reflect: slice index out of range")
		}
		return Value{v.t.elem, unsafe.Add(v.word(), i*v.t.elem.size), canAddress | v.f&hidden}
	case Array:
		if uint(i) >= uint(v.t.length) {
			panic("reflect: array index out of range")
		}
		return Value{v.t.elem, unsafe.Add(v.p, i*v.t.elem.size), v.f}
	case String:
		s := *(*string)(v.p)
		if uint(i) >= uint(len(s)) {
			panic("reflect: string index out of range")
		}
		c := new(byte)
		*c = s[i]
		return Value{(*rtype)(describe(*c)), unsafe.Pointer(c), v.f & hidden}
	}
	v.wrong("Index")
	return Value{}
}

func (v Value) NumField() int {
	if v.Kind() != Struct {
		v.wrong("NumField")
	}
	return v.t.count
}

func (v Value) Field(i int) Value {
	if v.Kind() != Struct {
		v.wrong("Field")
	}
	if uint(i) >= uint(v.t.count) {
		panic("reflect: Field index out of range")
	}
	f := at(v.t.fields, i)
	flags := v.f
	if f.home != "" {
		flags |= hidden
	}
	return Value{f.t, unsafe.Add(v.p, f.offset), flags}
}

func (v Value) FieldByIndex(index []int) Value {
	for i, x := range index {
		if i > 0 && v.Kind() == Pointer {
			if v.IsNil() {
				panic("reflect: indirection through nil pointer to embedded struct")
			}
			v = v.Elem()
		}
		v = v.Field(x)
	}
	return v
}

func (v Value) FieldByName(name string) Value {
	if f, ok := v.t.FieldByName(name); ok {
		return v.FieldByIndex(f.Index)
	}
	return Value{}
}

func (v Value) Pointer() uintptr              { return uintptr(v.word()) }
func (v Value) UnsafePointer() unsafe.Pointer { return v.word() }
func (v Value) NumMethod() int {
	if v.t == nil {
		v.wrong("NumMethod")
	}
	return v.t.NumMethod()
}

func (v Value) mustSet(method string) {
	if !v.CanSet() {
		panic("reflect: reflect.Value." + method + " using unaddressable value or value obtained using unexported field")
	}
}

// assigned returns V as a value of type T.
func (v Value) assigned(t *rtype, method string) Value {
	if v.t == nil {
		v.wrong(method)
	}
	if v.t == t {
		return v
	}
	if t.kind == 13 && v.t.Implements(t) {
		held := new(any)
		*held = v.boxed()
		return Value{t, unsafe.Pointer(held), 0}
	}
	if !v.t.AssignableTo(t) {
		panic("reflect." + method + ": value of type " + v.t.name + " is not assignable to type " + t.name)
	}
	v.t = t
	return v
}

func (v Value) Set(x Value) {
	v.mustSet("Set")
	x.assigned(v.t, "Set").store(v.p)
}

func (v Value) SetZero() {
	v.mustSet("SetZero")
	move(v.p, allocate(v.t.size), v.t.size)
}

func (v Value) SetBool(x bool) { v.mustSet("SetBool"); *(*bool)(v.p) = x }

func (v Value) SetInt(x int64) {
	v.mustSet("SetInt")
	if !v.CanInt() {
		v.wrong("SetInt")
	}
	v.putInt(x)
}

func (v Value) putInt(x int64) {
	switch v.t.size {
	case 1:
		*(*int8)(v.p) = int8(x)
	case 2:
		*(*int16)(v.p) = int16(x)
	case 4:
		*(*int32)(v.p) = int32(x)
	default:
		*(*int64)(v.p) = x
	}
}

func (v Value) SetUint(x uint64) {
	v.mustSet("SetUint")
	if !v.CanUint() {
		v.wrong("SetUint")
	}
	v.putInt(int64(x))
}

func (v Value) SetFloat(x float64) {
	v.mustSet("SetFloat")
	if !v.CanFloat() {
		v.wrong("SetFloat")
	}
	v.putFloat(x)
}

func (v Value) putFloat(x float64) {
	if v.t.size == 4 {
		*(*float32)(v.p) = float32(x)
	} else {
		*(*float64)(v.p) = x
	}
}

func (v Value) SetString(x string) {
	v.mustSet("SetString")
	if v.Kind() != String {
		v.wrong("SetString")
	}
	*(*string)(v.p) = x
}

func (v Value) SetBytes(x []byte) { v.mustSet("SetBytes"); *v.header() = x }

func (v Value) OverflowInt(x int64) bool {
	shift := 64 - uint(v.t.size)*8
	return x != x<<shift>>shift
}

func (v Value) OverflowUint(x uint64) bool {
	shift := 64 - uint(v.t.size)*8
	return x != x<<shift>>shift
}

func (v Value) OverflowFloat(x float64) bool {
	if v.t.size == 8 {
		return false
	}
	if x < 0 {
		x = -x
	}
	return x > 3.40282346638528859811704183484516925440e+38 && x <= 1.79769313486231570814527423731704356798070e+308
}

func (v Value) SetLen(n int) {
	v.mustSet("SetLen")
	s := v.header()
	if uint(n) > uint(cap(*s)) {
		panic("reflect: slice length out of range in SetLen")
	}
	*s = (*s)[:n]
}

func (v Value) SetCap(n int) { v.mustSet("SetCap"); s := v.header(); *s = (*s)[:len(*s):n] }

func (v Value) Grow(n int) {
	v.mustSet("Grow")
	if s := v.header(); len(*s)+n > cap(*s) {
		grow(v.p, n, v.t.elem.size)
	}
}

func (v Value) Slice(i, j int) Value {
	switch v.Kind() {
	case String:
		s := new(string)
		*s = (*(*string)(v.p))[i:j]
		return Value{v.t, unsafe.Pointer(s), v.f & hidden}
	case Slice, Array:
		from, room, t := v.p, v.t.length, v.t
		if v.Kind() == Slice {
			from, room = v.word(), v.Cap()
		} else {
			if !v.CanAddr() {
				panic("reflect.Value.Slice: slice of unaddressable array")
			}
			t = SliceOf(v.t.elem).common()
		}
		if i < 0 || j < i || j > room {
			panic("reflect.Value.Slice: slice index out of bounds")
		}
		return Value{t, sliceOf(unsafe.Add(from, i*v.t.elem.size), j-i, room-i), v.f & hidden}
	}
	v.wrong("Slice")
	return Value{}
}

func sliceOf(p unsafe.Pointer, n, c int) unsafe.Pointer {
	s := new([]byte)
	*s = unsafe.Slice((*byte)(p), c)[:n]
	return unsafe.Pointer(s)
}

func Zero(t Type) Value {
	if t == nil {
		panic("reflect: Zero(nil)")
	}
	r := t.common()
	return Value{r, allocate(r.size), 0}
}

func New(t Type) Value {
	r := t.common()
	return NewAt(t, allocate(r.size))
}

func NewAt(t Type, p unsafe.Pointer) Value {
	return Value{t.common().pointerTo(), p, directPointer}
}

func MakeSlice(t Type, n, c int) Value {
	r := t.common()
	return Value{r, sliceOf(allocate(c*r.elem.size), n, c), 0}
}

func MakeMap(t Type) Value { return MakeMapWithSize(t, 0) }

func MakeMapWithSize(t Type, n int) Value {
	r := t.common()
	held := new(unsafe.Pointer)
	*held = mapNew(unsafe.Pointer(r.key), unsafe.Pointer(r.elem), n)
	return Value{r, unsafe.Pointer(held), 0}
}

func Append(s Value, x ...Value) Value {
	held := new([]byte)
	*held = *s.header()
	out := Value{s.t, unsafe.Pointer(held), canAddress}
	n := out.Len()
	out.Grow(len(x))
	out.SetLen(n + len(x))
	for i, v := range x {
		out.Index(n + i).Set(v)
	}
	out.f = 0
	return out
}

func AppendSlice(s, t Value) Value {
	for i := range t.Len() {
		s = Append(s, t.Index(i))
	}
	return s
}

func Copy(to, from Value) int {
	n := min(to.Len(), from.Len())
	if n > 0 {
		source := from.p
		if from.Kind() != Array {
			source = from.word()
		}
		target := to.p
		if to.Kind() == Slice {
			target = to.word()
		}
		move(target, source, n*to.t.elem.size)
	}
	return n
}

func (v Value) copied(t *rtype, p unsafe.Pointer) Value {
	held := allocate(t.size)
	move(held, p, t.size)
	return Value{t, held, v.f & hidden}
}

func (v Value) MapIndex(key Value) Value {
	if v.Kind() != Map {
		v.wrong("MapIndex")
	}
	p := mapFind(v.word(), key.assigned(v.t.key, "Value.MapIndex").keyData())
	if p == nil {
		return Value{}
	}
	return v.copied(v.t.elem, p)
}

func (v Value) MapKeys() []Value {
	keys := make([]Value, 0, v.Len())
	for it := v.MapRange(); it.Next(); {
		keys = append(keys, it.Key())
	}
	return keys
}

func (v Value) SetMapIndex(key, elem Value) {
	key = key.assigned(v.t.key, "Value.SetMapIndex")
	if elem.t == nil {
		mapDelete(v.word(), key.keyData())
		return
	}
	elem = elem.assigned(v.t.elem, "Value.SetMapIndex")
	elem.store(mapPut(v.word(), key.keyData()))
}

func (v Value) Clear() {
	if v.Kind() == Map {
		// A NaN key cannot be found again by equality.
		mapClear(v.word())
		return
	}
	if v.Kind() != Slice {
		v.wrong("Clear")
	}
	for i := range v.Len() {
		v.Index(i).SetZero()
	}
}

type MapIter struct {
	m Value
	i int
}

func (v Value) MapRange() *MapIter {
	if v.Kind() != Map {
		v.wrong("MapRange")
	}
	return &MapIter{v, -1}
}

func (it *MapIter) Next() bool {
	it.i = mapNext(it.m.word(), it.i+1)
	if it.i < 0 {
		it.i = 1 << 60
		return false
	}
	return true
}

func (it *MapIter) Key() Value           { return it.m.copied(it.m.t.key, mapKey(it.m.word(), it.i)) }
func (it *MapIter) Value() Value         { return it.m.copied(it.m.t.elem, mapValue(it.m.word(), it.i)) }
func (it *MapIter) Reset(v Value)        { it.m, it.i = v, -1 }
func (v Value) SetIterKey(it *MapIter)   { v.Set(it.Key()) }
func (v Value) SetIterValue(it *MapIter) { v.Set(it.Value()) }

func (v Value) CanConvert(t Type) bool { return v.t.ConvertibleTo(t) }

func (v Value) Convert(t Type) Value {
	to := t.common()
	out := Value{to, allocate(to.size), v.f & hidden}
	a, b := v.Kind(), to.Kind()
	switch {
	case to.kind == 13 && v.t.Implements(t):
		*(*any)(out.p) = v.boxed()
	case alike(v.t, to):
		v.store(out.p)
	case numeric(a) && numeric(b):
		switch {
		case b >= Float32 && a >= Float32:
			out.putFloat(v.Float())
		case b >= Float32 && a >= Uint:
			out.putFloat(float64(v.Uint()))
		case b >= Float32:
			out.putFloat(float64(v.Int()))
		case a >= Float32 && b >= Uint:
			out.putInt(int64(uint64(v.Float())))
		case a >= Float32:
			out.putInt(int64(v.Float()))
		case a >= Uint:
			out.putInt(int64(v.Uint()))
		default:
			out.putInt(v.Int())
		}
	case b == String && a >= Int && a <= Uint-1:
		*(*string)(out.p) = string(rune(v.Int()))
	case b == String && a >= Uint && a <= Uintptr:
		*(*string)(out.p) = string(rune(v.Uint()))
	case b == String && bytesOrRunes(v.t):
		if v.t.elem.size == 1 {
			*(*string)(out.p) = string(*(*[]byte)(v.p))
		} else {
			*(*string)(out.p) = string(*(*[]rune)(v.p))
		}
	case a == String && bytesOrRunes(to):
		if to.elem.size == 1 {
			*(*[]byte)(out.p) = []byte(*(*string)(v.p))
		} else {
			*(*[]rune)(out.p) = []rune(*(*string)(v.p))
		}
	default:
		panic("reflect.Value.Convert: value of type " + v.t.name + " cannot be converted to type " + to.name)
	}
	return out
}

func (v Value) Comparable() bool {
	if v.Kind() == Interface {
		return v.IsNil() || v.Elem().Comparable()
	}
	return v.t == nil || v.t.Comparable()
}

func (v Value) Equal(u Value) bool {
	if v.Kind() == Interface {
		v = v.Elem()
	}
	if u.Kind() == Interface {
		u = u.Elem()
	}
	if v.t == nil || u.t == nil {
		return v.t == u.t
	}
	if v.t != u.t {
		return false
	}
	if v.t.kind == 7 {
		return v.word() == u.word()
	}
	return equal(unsafe.Pointer(v.t), v.p, u.p)
}

// Swapper returns a function that exchanges two elements of a slice.
func Swapper(slice any) func(i, j int) {
	v := ValueOf(slice)
	if v.Kind() != Slice {
		v.wrong("Swapper")
	}
	size, base, n := v.t.elem.size, v.word(), v.Len()
	held := allocate(size)
	return func(i, j int) {
		if uint(i) >= uint(n) || uint(j) >= uint(n) {
			panic("reflect: slice index out of range")
		}
		a, b := unsafe.Add(base, i*size), unsafe.Add(base, j*size)
		move(held, a, size)
		move(a, b, size)
		move(b, held, size)
	}
}

type visit struct {
	a, b unsafe.Pointer
	t    *rtype
}

func DeepEqual(x, y any) bool {
	if x == nil || y == nil {
		return x == y
	}
	a, b := ValueOf(x), ValueOf(y)
	return a.t == b.t && deep(a, b, map[visit]bool{})
}

func deep(a, b Value, seen map[visit]bool) bool {
	if a.t == nil || b.t == nil {
		return a.t == b.t
	}
	if a.t != b.t {
		return false
	}
	switch a.Kind() {
	case Pointer, Map, Slice:
		if a.word() != nil && b.word() != nil {
			v := visit{a.word(), b.word(), a.t}
			if a.Kind() != Slice && seen[v] {
				return true
			}
			seen[v] = true
		}
	}
	switch a.Kind() {
	case Array, Slice:
		if a.Kind() == Slice && (a.IsNil() != b.IsNil()) || a.Len() != b.Len() {
			return false
		}
		for i := range a.Len() {
			if !deep(a.Index(i), b.Index(i), seen) {
				return false
			}
		}
		return true
	case Interface, Pointer:
		if a.IsNil() || b.IsNil() {
			return a.IsNil() == b.IsNil()
		}
		return a.Kind() == Pointer && a.word() == b.word() || deep(a.Elem(), b.Elem(), seen)
	case Struct:
		for i := range a.NumField() {
			if !deep(a.Field(i), b.Field(i), seen) {
				return false
			}
		}
		return true
	case Map:
		if a.IsNil() != b.IsNil() || a.Len() != b.Len() {
			return false
		}
		if a.word() == b.word() {
			return true
		}
		for it := a.MapRange(); it.Next(); {
			other := b.MapIndex(it.Key())
			if !other.IsValid() || !deep(it.Value(), other, seen) {
				return false
			}
		}
		return true
	case Func:
		return a.IsNil() && b.IsNil()
	}
	return equal(unsafe.Pointer(a.t), a.p, b.p)
}

func (v Value) Complex() complex128 {
	switch v.Kind() {
	case Complex64:
		return complex128(*(*complex64)(v.p))
	case Complex128:
		return *(*complex128)(v.p)
	}
	v.wrong("Complex")
	return 0
}

func (v Value) SetComplex(x complex128) {
	v.mustSet("SetComplex")
	if v.t.size == 8 {
		*(*complex64)(v.p) = complex64(x)
	} else {
		*(*complex128)(v.p) = x
	}
}
