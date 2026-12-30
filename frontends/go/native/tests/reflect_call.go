package main

import "reflect"

type Counter struct{ N int }

func (c *Counter) Add(x int) int { c.N += x; return c.N }
func (c Counter) Read() int      { return c.N }
func (c Counter) private()       {}

type Alias struct{ Counter }
type Reader interface{ Read() int }

func catches(f func()) { defer func() { println(recover() != nil) }(); f() }
func main() {
	c := Counter{5}
	v := reflect.ValueOf(&c)
	m, ok := v.Type().MethodByName("Add")
	println(ok, m.Name, m.Index, m.Type.NumIn(), m.Type.In(0) == v.Type(), m.Type.NumOut())
	r := m.Func.Call([]reflect.Value{v, reflect.ValueOf(3)})
	println(r[0].Int(), c.N, v.NumMethod(), v.MethodByName("private").IsValid())
	add := v.Method(m.Index).Interface().(func(int) int)
	println(add(4))
	println(reflect.ValueOf(Alias{c}).MethodByName("Read").Call(nil)[0].Int())
	var reader Reader = &c
	it := reflect.ValueOf(&reader).Elem()
	im := it.Type().Method(0)
	println(im.Name, im.Type.NumIn(), im.Func.IsValid(), it.Method(0).Call(nil)[0].Int())
	f := reflect.ValueOf(func(p *Counter, xs ...int) (int, *Counter, any) {
		n := p.N
		for _, x := range xs {
			n += x
		}
		return n, p, "ok"
	})
	r = f.Call([]reflect.Value{v, reflect.ValueOf(1), reflect.ValueOf(2)})
	println(r[0].Int(), r[1].Interface().(*Counter) == &c, r[2].Interface().(string))
	println(f.CallSlice([]reflect.Value{v, reflect.ValueOf([]int{7, 9})})[0].Int(), f.Call([]reflect.Value{v})[0].Int())
	var nilFn func()
	catches(func() { reflect.ValueOf(nilFn).Call(nil) })
	catches(func() { m.Func.Call(nil) })
	catches(func() { v.Method(0).Call([]reflect.Value{reflect.ValueOf("bad")}) })
	catches(func() { v.Method(0).CallSlice(nil) })
	catches(func() { v.Method(-1) })
}
