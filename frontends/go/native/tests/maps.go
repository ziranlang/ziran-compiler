package main

import (
	"fmt"
	"maps"
	"math"
	"runtime"
)

type point struct{ x, y int }

var calls int

func next() int { calls++; return calls }

func text(i int) string {
	s := ""
	for range i % 41 {
		s += string(rune('a' + i%26))
	}
	return s + fmt.Sprint(i)
}

type label string

func overwrite(b []byte) string {
	b[0] = 'z'
	return "abc"
}

func readKeys() {
	var empty []byte
	b := []byte("abc")
	m := map[label]int{"": 3}
	m[label(b)] = 7
	v, ok := m[label(b)]
	fmt.Println(v, ok, m[label(empty)], label(b) == "abc", "ab" < string(b))
	saved := string(b)
	fmt.Println(string(b) == overwrite(b))
	fmt.Println(saved, string(b))
	v, ok = m[label(b)]
	fmt.Println(v, ok, m["abc"], m[label(b)])
	m[label(b)]++
	b[0] = 'x'
	fmt.Println(m["zbc"], m[label(b)])
	var nilMap map[string]int
	v, ok = nilMap[string(b)]
	fmt.Println(v, ok, nilMap[string(empty)])
	u := map[uint64]int{1<<64 - 1: 5}
	fmt.Println(u[1<<64-1], u[0])
}

func grow() {
	type id int64
	m := make(map[id]int, 13)
	for i := range 13 {
		m[id(i-8)] = i + 1
	}
	for i := range 8 {
		delete(m, id(i-8))
	}
	for i := range 4096 {
		m[id(-i-1)] += i
	}
	sum := 0
	for i := -4096; i < 5; i++ {
		sum += m[id(i)]
	}
	fmt.Println(len(m), sum, m[-1], m[0])
	clear(m)
	m[-1]++
	fmt.Println(len(m), m[-1], m[0])
	var missing map[int]int
	defer func() { fmt.Println(recover() != nil) }()
	missing[0]++
}

func clone() {
	type names map[int][]int
	var empty names
	fmt.Println(maps.Clone(empty) == nil, maps.Clone(names{}) != nil)
	m := names{}
	for i := range 1024 {
		m[i] = []int{i}
	}
	for i := 0; i < 1024; i += 3 {
		delete(m, i)
	}
	var copied names = maps.Clone(m)
	copied[1][0] = 71
	delete(copied, 2)
	copied[0] = []int{5}
	fmt.Println(m[1][0], m[2][0], len(m[0]), len(copied[2]), len(copied))
	clear(m)
	runtime.GC()
	sum := 0
	for k, v := range copied {
		sum += k + v[0]
	}
	fmt.Println(len(m), sum)
	floats := map[float64]int{}
	for i := range 20 {
		floats[math.NaN()] = i
	}
	other := maps.Clone(floats)
	clear(floats)
	sum = 0
	for _, v := range other {
		sum += v
	}
	fmt.Println(len(other), sum)
}

func main() {
	clone()
	grow()
	readKeys()
	m := map[int]int{}
	for i := range 3000 {
		m[i*7%1009] += i
	}
	for i := 0; i < 1009; i += 3 {
		delete(m, i)
	}
	_, zero := m[0]
	delete(m, 0)
	fmt.Println(len(m), zero, m[0], m[1], m[1008])
	m[0]++
	m[3] -= 5
	fmt.Println(len(m), m[0], m[3])
	sum, count := 0, 0
	for k, v := range m {
		sum += k*31 + v
		count++
	}
	fmt.Println(sum, count)

	s := map[string]int{}
	for i := range 5000 {
		s[text(i%700)] += i
	}
	for i := range 350 {
		delete(s, text(i*2))
	}
	missing := 0
	for i := range 700 {
		if _, ok := s[text(i)]; !ok {
			missing++
		}
	}
	s[""]++
	delete(s, "")
	_, empty := s[""]
	fmt.Println(len(s), missing, empty, s[text(1)], s[text(699)])

	once := map[int]string{}
	once[next()] += "a"
	once[next()] += "b"
	n := map[int]int{}
	n[next()]++
	n[next()]--
	fmt.Println(once, n, calls)

	p := map[point]float64{}
	a := map[any]int{}
	for i := range 40 {
		p[point{i % 5, i % 3}] += float64(i) / 2
		a[i%4]++
		a[fmt.Sprint(i%3)]++
		a[point{i % 2, 1}]++
	}
	delete(p, point{0, 0})
	fmt.Println(len(p), p[point{4, 2}], p[point{0, 0}], len(a), a[1], a["1"], a[point{1, 1}], a[int64(1)])

	c := map[string]complex128{}
	c["x"]++
	c["x"] *= 2i
	fmt.Println(c)

	for _, by := range []int{0, 2} {
		func() {
			defer func() { fmt.Println(recover(), len(n)) }()
			n[77] /= by
		}()
	}
	var none map[string]int
	defer func() { fmt.Println(recover()) }()
	fmt.Println(none["a"], len(none))
	none["a"]++
}
