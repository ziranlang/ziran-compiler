package main

import (
	"reflect"
	"unsafe"
)

type Embedded struct{ A, B uint32 }
type Record[T any] struct {
	Tag T
	Embedded
}

func offset[T any](r *Record[T]) uintptr { return unsafe.Offsetof(r.B) }
func align[T any](r *Record[T]) uintptr  { return unsafe.Alignof(r.Tag) }

func main() {
	var r *Record[int64]
	println(offset(r), align(r))
	calls := 0
	type Key struct{ A, _, B int64 }
	k := Key{1, func() int64 { calls++; return 20 }(), 3}
	println(calls, reflect.ValueOf(k).Field(1).Int())
	m := map[Key]int{k: 42}
	(*[3]int64)(unsafe.Pointer(&k))[1] = 7
	println(m[k])
}
