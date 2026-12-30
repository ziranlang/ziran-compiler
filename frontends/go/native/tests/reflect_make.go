package main

import (
	"reflect"
	"runtime"
)

type Pair struct{ X, Y int }
type Callback func(*int, ...int) (Pair, any)

func reject(f func()) { defer func() { println(recover() != nil) }(); f() }
func main() {
	n := 3
	var saved reflect.Value
	made := reflect.MakeFunc(reflect.TypeFor[Callback](), func(args []reflect.Value) []reflect.Value {
		saved = args[1]
		sum := int(args[0].Elem().Int())
		for i := 0; i < saved.Len(); i++ {
			sum += int(saved.Index(i).Int())
		}
		return []reflect.Value{reflect.ValueOf(Pair{sum, saved.Len()}), reflect.ValueOf("yes")}
	})
	cb := made.Interface().(Callback)
	p, v := cb(&n, 4, 7)
	runtime.GC()
	println(p.X, p.Y, v.(string), saved.CanAddr(), saved.Index(1).Int())
	result := made.Call([]reflect.Value{reflect.ValueOf(&n), reflect.ValueOf(9)})
	println(result[0].Interface().(Pair).X, result[1].Interface().(string))
	empty := reflect.MakeFunc(reflect.TypeOf((func())(nil)), func(args []reflect.Value) []reflect.Value { println(len(args)); return nil })
	empty.Interface().(func())()
	reject(func() { reflect.MakeFunc(reflect.TypeOf(1), nil) })
	reject(func() {
		reflect.MakeFunc(reflect.TypeOf((func() int)(nil)), func([]reflect.Value) []reflect.Value { return nil }).Interface().(func() int)()
	})
	reject(func() {
		reflect.MakeFunc(reflect.TypeOf((func() int)(nil)), func([]reflect.Value) []reflect.Value { return []reflect.Value{reflect.ValueOf("bad")} }).Interface().(func() int)()
	})
}
