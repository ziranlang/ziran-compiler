package main

import (
	"fmt"
	"math"
	"reflect"
	"unsafe"
)

type Chain *Chain

func main() {
	var head Chain
	for range 10 {
		next := new(Chain)
		*next = head
		head = next
	}
	n := 0
	for head != nil {
		n++
		head = *head
	}
	fmt.Println(n)
	println()
	var p unsafe.Pointer
	t := reflect.TypeOf(p)
	println(t.PkgPath(), t.Name(), p)
	var b []byte
	_ = [0]byte(b)
	b = make([]byte, 5, 6)
	copy(b, "12346")
	b = append(b[:4], '5', b[4])
	println(string(b))
	m := map[float64]int{math.NaN(): 1, math.NaN(): 2}
	v := reflect.ValueOf(m)
	it := v.MapRange()
	println(it.Next())
	v.Clear()
	println(it.Next(), len(m))
	m[2] = 3
	println(len(m), m[2])
	var a *[2]int
	for i := range a {
		println(i)
	}
	defer func() { println(recover() != nil) }()
	for _, value := range a {
		println(value)
	}
}
