// Package reflect names the reflection implementation in internal/reflectlite.
package reflect

import (
	"internal/reflectlite"
	"unsafe"
)

type (
	Kind        = reflectlite.Kind
	ChanDir     = reflectlite.ChanDir
	Type        = reflectlite.Type
	Method      = reflectlite.Method
	StructField = reflectlite.StructField
	StructTag   = reflectlite.StructTag
	Value       = reflectlite.Value
	ValueError  = reflectlite.ValueError
	MapIter     = reflectlite.MapIter
)

const (
	Invalid       = reflectlite.Invalid
	Bool          = reflectlite.Bool
	Int           = reflectlite.Int
	Int8          = reflectlite.Int8
	Int16         = reflectlite.Int16
	Int32         = reflectlite.Int32
	Int64         = reflectlite.Int64
	Uint          = reflectlite.Uint
	Uint8         = reflectlite.Uint8
	Uint16        = reflectlite.Uint16
	Uint32        = reflectlite.Uint32
	Uint64        = reflectlite.Uint64
	Uintptr       = reflectlite.Uintptr
	Float32       = reflectlite.Float32
	Float64       = reflectlite.Float64
	Complex64     = reflectlite.Complex64
	Complex128    = reflectlite.Complex128
	Array         = reflectlite.Array
	Chan          = reflectlite.Chan
	Func          = reflectlite.Func
	Interface     = reflectlite.Interface
	Map           = reflectlite.Map
	Pointer       = reflectlite.Pointer
	Slice         = reflectlite.Slice
	String        = reflectlite.String
	Struct        = reflectlite.Struct
	UnsafePointer = reflectlite.UnsafePointer
	Ptr           = reflectlite.Ptr
	RecvDir       = reflectlite.RecvDir
	SendDir       = reflectlite.SendDir
	BothDir       = reflectlite.BothDir
)

func TypeOf(v any) Type                    { return reflectlite.TypeOf(v) }
func TypeFor[T any]() Type                 { return reflectlite.TypeFor[T]() }
func PointerTo(t Type) Type                { return reflectlite.PointerTo(t) }
func PtrTo(t Type) Type                    { return reflectlite.PtrTo(t) }
func SliceOf(t Type) Type                  { return reflectlite.SliceOf(t) }
func MapOf(k, e Type) Type                 { return reflectlite.MapOf(k, e) }
func ValueOf(i any) Value                  { return reflectlite.ValueOf(i) }
func Indirect(v Value) Value               { return reflectlite.Indirect(v) }
func Zero(t Type) Value                    { return reflectlite.Zero(t) }
func New(t Type) Value                     { return reflectlite.New(t) }
func NewAt(t Type, p unsafe.Pointer) Value { return reflectlite.NewAt(t, p) }
func MakeSlice(t Type, n, c int) Value     { return reflectlite.MakeSlice(t, n, c) }
func MakeMap(t Type) Value                 { return reflectlite.MakeMap(t) }
func MakeMapWithSize(t Type, n int) Value  { return reflectlite.MakeMapWithSize(t, n) }
func Append(s Value, x ...Value) Value     { return reflectlite.Append(s, x...) }
func AppendSlice(s, t Value) Value         { return reflectlite.AppendSlice(s, t) }
func Copy(to, from Value) int              { return reflectlite.Copy(to, from) }
func Swapper(slice any) func(i, j int)     { return reflectlite.Swapper(slice) }
func DeepEqual(x, y any) bool              { return reflectlite.DeepEqual(x, y) }

func VisibleFields(t Type) []StructField {
	var list []StructField
	var walk func(t Type, path []int)
	walk = func(t Type, path []int) {
		for i := range t.NumField() {
			f := t.Field(i)
			f.Index = append(append([]int(nil), path...), i)
			if best, ok := t.FieldByName(f.Name); ok && len(best.Index) == 1 {
				list = append(list, f)
			}
			if inner := f.Type; f.Anonymous {
				if inner.Kind() == Pointer {
					inner = inner.Elem()
				}
				if inner.Kind() == Struct {
					walk(inner, f.Index)
				}
			}
		}
	}
	walk(t, nil)
	return list
}

type StringHeader struct {
	Data uintptr
	Len  int
}

type SliceHeader struct {
	Data uintptr
	Len  int
	Cap  int
}

func TypeAssert[T any](v Value) (T, bool) { x, ok := v.Interface().(T); return x, ok }

func MakeFunc(typ Type, fn func([]Value) []Value) Value { return reflectlite.MakeFunc(typ, fn) }
