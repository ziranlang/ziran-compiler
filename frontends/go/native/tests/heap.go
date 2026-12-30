package main

import (
	"fmt"
	"runtime"
	"runtime/debug"
	"sort"
	"strings"
)

type tree struct {
	left, right *tree
	value       int
}

func grow(depth int) *tree {
	if depth == 0 {
		return &tree{value: 1}
	}
	return &tree{grow(depth - 1), grow(depth - 1), depth}
}

func (t *tree) sum() int {
	if t == nil {
		return 0
	}
	return t.value + t.left.sum() + t.right.sum()
}

type list struct {
	next *list
	text string
	any  any
}

var kept = map[string]*list{}

func waste(n int) (total int) {
	for i := range n {
		b := make([]byte, 100+i%5000)
		b[len(b)-1] = byte(i)
		total += int(b[len(b)-1])
	}
	return
}

func inside() []int {
	big := make([]int, 5000)
	for i := range big {
		big[i] = i
	}
	return big[4990:] // Only the end of the block is still known.
}

func deep(n int, l *list) int {
	mine := &list{next: l, text: strings.Repeat("d", n%7+1)}
	if n == 0 {
		runtime.GC()
		count := 0
		for x := mine; x != nil; x = x.next {
			count += len(x.text)
		}
		return count
	}
	count := deep(n-1, mine)
	return count + len(mine.text)
}

func main() {
	long := grow(14)
	for round := range 30 {
		if got := grow(10).sum(); got != grow(10).sum() {
			fmt.Println("tree", got)
		}
		kept[fmt.Sprint("key", round)] = &list{kept[fmt.Sprint("key", round-1)], strings.Repeat("x", round), round}
		waste(200)
	}
	fmt.Println(long.sum())
	for l := kept["key29"]; l != nil; l = l.next {
		if len(l.text) != l.any.(int) {
			fmt.Println("list", l.text, l.any)
		}
	}
	tail := inside()
	fmt.Println(waste(3000), tail, deep(300, nil))

	// Waiting goroutines keep what only their stacks know.
	in, out, stop := make(chan int), make(chan string), make(chan bool)
	for i := range 50 {
		go func() {
			mine := []string{fmt.Sprint("worker ", i)}
			var held [3]*list
			held[i%3] = &list{text: mine[0] + "!"}
			for n := range in {
				mine = append(mine, fmt.Sprint(n))
				waste(n % 20)
				out <- held[i%3].text[:6]
			}
			stop <- strings.HasPrefix(mine[0], "worker")
		}()
	}
	seen := 0
	for i := range 500 {
		go func() { in <- i }()
		if <-out == "worker" {
			seen++
		}
	}
	runtime.GC()
	close(in)
	for range 50 {
		if !<-stop {
			fmt.Println("lost a worker")
		}
	}
	fmt.Println(seen)

	m := map[int][]string{}
	for i := range 20000 {
		m[i%700] = append(m[i%700], strings.ToUpper(fmt.Sprint("v", i)))
		if i%3 == 0 {
			delete(m, i%350)
		}
	}
	keys := make([]int, 0, len(m))
	letters := 0
	for k, v := range m {
		keys = append(keys, k)
		for _, s := range v {
			letters += len(s)
			if s[0] != 'V' {
				fmt.Println("map", k, s)
			}
		}
	}
	sort.Ints(keys)
	fmt.Println(len(keys), keys[:3], letters)

	func() {
		defer func() { fmt.Println(recover()) }()
		text := fmt.Sprint("a panic ", 1)
		defer runtime.GC()
		defer waste(500)
		panic(text)
	}()

	// 600 MB in all, far more than the program holds at once.
	total := 0
	for i := range 600 {
		b := make([]byte, 1<<20)
		b[i] = 1
		total += len(b)
	}
	var s runtime.MemStats
	runtime.ReadMemStats(&s)
	fmt.Println(total>>20, s.TotalAlloc > 600<<20, s.Sys < 500<<20, s.NumGC > 5)
	old := debug.SetGCPercent(50)
	fmt.Println(old, debug.SetGCPercent(old), long.sum())
}
