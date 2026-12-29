package main

import "fmt"

type Whole interface{ ~int }

func twice[T Whole](x T) T             { return x + x }
func apply(f func(int) int, n int) int { return f(n) }

type Counter struct{ N int }

func (c Counter) Add(n int) int { return c.N + n }
func inc(p *int)                { *p += 1 }
func main() {
	base := 4
	inc(&base)
	f := func(n int) int { return n + base }
	c := Counter{N: 3}
	add := Counter.Add
	fmt.Println(twice[int](base), apply(f, 3), add(c, 4))
}
