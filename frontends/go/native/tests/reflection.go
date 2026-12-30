package main

import (
	"reflect"
	"unsafe"
)

type signed int64
type native int
type token uintptr
type packet struct{ Payload []byte }

func main() {
	for _, v := range []any{false, native(1), int8(1), int16(1), int32(1), signed(1), uint(1), uint8(1), uint16(1), uint32(1), uint64(1), token(1), float32(1), float64(1), complex64(1), complex128(1), [1]int{}, (chan int)(nil), (func())(nil), map[int]string{}, (*int)(nil), []byte{}, "", packet{}, unsafe.Pointer(nil)} {
		println(int(reflect.TypeOf(v).Kind()), int(reflect.ValueOf(v).Kind()))
	}
	t := reflect.TypeOf(packet{})
	println(int(reflect.TypeFor[any]().Kind()), int(reflect.PointerTo(t).Kind()), int(reflect.SliceOf(t).Kind()), int(reflect.MapOf(t.Field(0).Type.Elem(), t).Kind()))
}
