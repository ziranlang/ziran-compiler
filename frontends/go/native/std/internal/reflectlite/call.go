package reflectlite

import "unsafe"

// The first word is the normal function code. The optional receiver is the
// same data word used for an interface call. See GoBoundMethod in runtime.h.
type methodClosure struct {
	code     int32
	receiver unsafe.Pointer
}

func methodFunc(t *rtype, code int32, data unsafe.Pointer) Value {
	cell := new(*methodClosure)
	*cell = &methodClosure{code, data}
	return Value{t, unsafe.Pointer(cell), 0}
}

func (v Value) Method(i int) Value {
	if !v.IsValid() {
		v.wrong("Method")
	}
	m := v.t.methodInfo(i)
	if m == nil {
		panic("reflect: Method index out of range")
	}
	if v.Kind() == Interface {
		if v.IsNil() {
			panic("reflect: Method on nil interface value")
		}
		name, home := m.names()
		if home != "" {
			panic("reflect: unexported method")
		}
		return v.Elem().MethodByName(name)
	}
	p := v.p
	if v.Kind() == Pointer {
		p = v.word()
	}
	f := methodFunc(m.boundType, m.bound, p)
	f.f |= v.f & hidden
	return f
}

func (v Value) MethodByName(name string) Value {
	if !v.IsValid() {
		v.wrong("MethodByName")
	}
	if m, ok := v.t.MethodByName(name); ok {
		return v.Method(m.Index)
	}
	return Value{}
}

// invoke is emitted with one entry per reachable Go function signature.
func invoke(t, fn unsafe.Pointer, in, out *unsafe.Pointer)

func (v Value) Call(in []Value) []Value      { return v.call("Call", in, false) }
func (v Value) CallSlice(in []Value) []Value { return v.call("CallSlice", in, true) }

func (v Value) call(op string, in []Value, slice bool) []Value {
	if v.Kind() != Func {
		v.wrong(op)
	}
	if !v.CanInterface() {
		panic("reflect: reflect.Value." + op + " using value obtained using unexported field")
	}
	fn := v.word()
	if fn == nil {
		panic("reflect.Value." + op + ": call of nil function")
	}
	t := v.t
	if slice && !t.IsVariadic() {
		panic("reflect: CallSlice of non-variadic function")
	}
	pack := t.IsVariadic() && !slice
	fixed := t.ins
	if pack {
		fixed--
	}
	if len(in) < fixed {
		panic("reflect: " + op + " with too few input arguments")
	}
	if !pack && len(in) > fixed {
		panic("reflect: " + op + " with too many input arguments")
	}
	for _, x := range in {
		if !x.IsValid() {
			panic("reflect: " + op + " using zero Value argument")
		}
		if !x.CanInterface() {
			panic("reflect: reflect.Value." + op + " using value obtained using unexported field")
		}
	}
	// Reserve a slot for &args[0] even when there are no arguments.
	args := make([]unsafe.Pointer, t.ins+1)
	for i := 0; i < fixed; i++ {
		args[i] = in[i].assigned(*at(t.params, i), op).keyData()
	}
	if pack {
		n := len(in) - fixed
		tail := MakeSlice(*at(t.params, fixed), n, n)
		for j := 0; j < n; j++ {
			tail.Index(j).Set(in[fixed+j])
		}
		args[fixed] = tail.p
	}
	var results []Value
	slots := make([]unsafe.Pointer, t.outs+1)
	if t.outs > 0 {
		results = make([]Value, t.outs)
	}
	for i := range results {
		results[i] = Zero(*at(t.params, t.ins+i))
		slots[i] = results[i].p
	}
	invoke(unsafe.Pointer(t), fn, &args[0], &slots[0])
	return results
}

// The compiler generates the typed entry for each concrete function type.
type madeFunc struct {
	code     int32
	typ      *rtype
	callback func([]Value) []Value
}

func makerCode(t unsafe.Pointer) int32

func MakeFunc(typ Type, fn func([]Value) []Value) Value {
	if typ == nil || typ.Kind() != Func {
		panic("reflect: call of MakeFunc with non-Func type")
	}
	t := typ.common()
	cell := new(*madeFunc)
	*cell = &madeFunc{makerCode(unsafe.Pointer(t)), t, fn}
	return Value{t, unsafe.Pointer(cell), 0}
}

// runMade is entered from a typed closure in the generated program. Input
// values passed to the callback are ordinary, non-addressable copies.
func runMade(env unsafe.Pointer, in, out *unsafe.Pointer) {
	f := (*madeFunc)(env)
	t := f.typ
	args := make([]Value, t.ins)
	for i := range args {
		arg := *at(t.params, i)
		data := allocate(arg.size)
		move(data, *at(in, i), arg.size)
		args[i] = Value{arg, data, 0}
	}
	values := f.callback(args)
	if len(values) != t.outs {
		panic("reflect: wrong return count from function created by MakeFunc")
	}
	for i, x := range values {
		if !x.IsValid() {
			panic("reflect: function created by MakeFunc returned zero Value")
		}
		if !x.CanInterface() {
			panic("reflect: function created by MakeFunc returned value obtained from unexported field")
		}
		x.assigned(*at(t.params, t.ins+i), "MakeFunc").store(*at(out, i))
	}
}
