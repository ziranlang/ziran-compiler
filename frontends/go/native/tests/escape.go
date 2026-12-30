package main

import (
	"fmt"
	"strings"
)

type node struct {
	value int
	next  *node
	data  [4]int
}

var kept *node
var keptSlice []int

func (n *node) self() *node   { return n }
func (n *node) keep()         { kept = n }
func (n *node) add(k int)     { n.value += k }
func (n *node) chain() *node  { n.add(1); return n.self() }
func (n *node) inner() *int   { return &n.data[1] }
func (n *node) link(to *node) { n.next = to }
func (n *node) all() []int    { return n.data[:] }
func (n node) copied() int    { n.value *= 2; return n.value }
func pass(n *node) *node      { m := n; return m }
func alias(n *node) int       { m := n; m.value++; p := &m.data; p[0] = m.value; return p[0] }
func store(n *node)           { m := n; q := m; kept = q }
func deep(n *node, k int) *node {
	if k == 0 {
		return n
	}
	return deep(n, k-1)
}
func fill(b []int) {
	for i := range b {
		b[i] = i + 1
	}
}
func hold(b []int) { keptSlice = b[1:] }
func either(a, b *node, first bool) *node {
	if first {
		return a
	}
	return b
}
func two(n *node) (*node, int) { return n, 1 }

func leaves(i int) *node      { n := node{value: i}; return n.self() }
func leavesDeep(i int) *node  { n := node{value: i}; return deep(&n, 3) }
func leavesPass(i int) *node  { n := node{value: i}; m := pass(&n); return m }
func leavesInner(i int) *int  { n := node{}; n.data[1] = i; return n.inner() }
func leavesSlice(i int) []int { n := node{}; n.data[2] = i; return n.all()[1:] }
func leavesTwo(i int) *node   { n := node{value: i}; m, _ := two(&n); return m }
func leavesEither(i int) *node {
	a, b := node{value: i}, node{value: -i}
	return either(&a, &b, i%2 == 0)
}
func leavesArray(i int) []int { var a [4]int; fill(a[:]); a[0] = i; return a[:2] }
func leavesClosure(i int) func() int {
	n := node{value: i}
	return func() int { n.add(1); return n.value }
}
func leavesBound(i int) func(int) { n := node{value: i}; n.keep(); return n.add }

func overwrite() int {
	var junk [64]int
	fill(junk[:])
	n := node{value: 99}
	n.add(junk[3])
	return n.copied() + alias(&n)
}

func keepEven(n *node, depth int) {
	if depth == 0 {
		kept = n
		return
	}
	keepOdd(n, depth-1)
}

func keepOdd(n *node, depth int) { keepEven(n, depth-1) }

func keepLocal(i int) {
	n := node{value: i}
	keepOdd(&n, 3)
}

func main() {
	keepLocal(57)
	overwrite()
	fmt.Println(kept.value)
	m := node{value: 21}
	r := (*node).self(&m)
	(*node).add(&m, 1)
	fmt.Println(node.copied(m), r.value)

	var list []*node
	for i := range 3 {
		list = append(list, leaves(i), leavesDeep(i), leavesPass(i), leavesTwo(i), leavesEither(i))
	}
	a, b, c, d := leavesInner(5), leavesSlice(6), leavesArray(7), leavesClosure(8)
	add := leavesBound(9)
	overwrite()
	add(1)
	for _, n := range list {
		fmt.Print(n.value, " ")
	}
	fmt.Println(*a, b, c, d(), d(), kept.value)

	// Each iteration has its own variable, also behind another pointer.
	var last, first *node
	for i := range 4 {
		n := node{value: i}
		if i == 1 {
			first = &n
		}
		last = &n
		last.add(10)
	}
	fmt.Println(first.value, last.value)
	for i := range 3 {
		n := node{value: i}
		store(&n)
		hold(n.data[:])
		n.data[2] = i
	}
	overwrite()
	fmt.Println(kept.value, keptSlice)

	head := node{value: 1}
	tail := node{value: 2}
	head.link(&tail)
	tail.add(5)
	fmt.Println(head.next.value, head.chain().value, overwrite())

	// Closures see changes, and copies of what never changes.
	x, y := 1, 2
	text := strings.Repeat("ab", 3)
	f := func() string { x += y; return fmt.Sprint(x, y, text) }
	fmt.Println(f(), f(), x)
	var fs []func() int
	for i := 0; i < 3; i++ {
		j := i * i
		fs = append(fs, func() int { return i*10 + j })
	}
	for _, f := range fs {
		fmt.Print(f(), " ")
	}
	var fact func(int) int
	fact = func(n int) int {
		if n < 2 {
			return 1
		}
		return n * fact(n-1)
	}
	fmt.Println(fact(6))
	z := 1
	g := func() int { return z }
	z = 2
	h := func() int { w := z; defer func() { w++ }(); return w }
	fmt.Println(g(), h())

	var sb strings.Builder
	for i := range 3 {
		sb.WriteString(text[:i+1])
		sb.WriteByte('-')
	}
	out := sb.String()
	overwrite()
	fmt.Println(out)

	done := make(chan *node)
	go func() { n := node{value: 3}; done <- &n }()
	n := <-done
	overwrite()
	fmt.Println(n.value)
	func() {
		n := node{value: 4}
		defer n.keep()
		n.add(1)
	}()
	overwrite()
	fmt.Println(kept.value)
	var i any = leaves(12)
	fmt.Println(i.(*node).value)
	fmt.Println(func() (r node) { p := &r; defer func() { recover(); p.value++ }(); p.value = 5; panic(1) }().value)
}
