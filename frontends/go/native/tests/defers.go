package main

import (
	"errors"
	"fmt"
	"os"
)

type log struct{ lines []string }

func (l *log) add(s string) { l.lines = append(l.lines, s) }

type closer interface{ Close() error }
type quiet struct{ l *log }

func (q quiet) Close() error { q.l.add("close"); recover(); return nil }

func helper() any { return recover() }

func plain(l *log, fail bool) int {
	defer l.add("plain 1")
	defer func() { l.add("plain 2") }()
	if fail {
		defer l.add("only when failing")
		panic("plain failed")
	}
	return len(l.lines)
}

// Only the deferred function itself recovers.
func outer(l *log, fail bool) (n int, err error) {
	defer func() {
		if r := recover(); r != nil {
			err = fmt.Errorf("recovered %v", r)
		}
	}()
	defer func() { l.add(fmt.Sprint("helper ", helper())) }()
	n = 7
	n = plain(l, fail)
	return n + 1, nil
}

func replaced() (text string) {
	defer func() { text = fmt.Sprint(recover()) }()
	defer func() { panic("second") }()
	defer func() { defer func() { recover() }(); panic("inner") }()
	panic("first")
}

func again() (text string) {
	defer func() { text += fmt.Sprint(" outer:", recover()) }()
	defer func() {
		text = fmt.Sprint(recover())
		panic("anew")
	}()
	panic("old")
}

func after() (text string) {
	defer func() { text += fmt.Sprint(" then ", recover()) }()
	defer func() { text += fmt.Sprint(recover()) }()
	panic(errors.New("once"))
}

func byInterface(l *log) {
	var c closer = quiet{l}
	defer c.Close()
	panic("by interface")
}

func byValue(f func()) (done bool) {
	defer f()
	return true
}

func loop(l *log) {
	for i := range 3 {
		defer l.add(fmt.Sprint("loop ", i))
		defer func() { l.add(fmt.Sprint("closure ", i)) }()
	}
	i := 0
more:
	defer l.add(fmt.Sprint("goto ", i))
	if i++; i < 3 {
		goto more
	}
}

func unnamed(m map[int]int) int {
	x := 1
	defer func() { x = 50; delete(m, 1) }()
	defer delete(m, 2)
	return x + len(m)
}

func shared() (get func() int, a, b int) {
	get = func() int { return a*10 + b }
	a, b = 1, 2
	return get, b, a
}

func nested(depth int) (sum int) {
	defer func() {
		if r := recover(); r != nil {
			sum = r.(int) + depth
			if depth%2 == 1 {
				panic(sum)
			}
		}
	}()
	if depth == 0 {
		panic(100)
	}
	return nested(depth-1) + 1000
}

func nilPointer() (err error) {
	defer func() { err = recover().(error) }()
	var l *log
	return errors.New(l.lines[0])
}

func each(yield func(int) bool) {
	defer fmt.Println("each done")
	_ = yield(1) && yield(2)
}

func over(l *log) int {
	for i := range each {
		defer l.add(fmt.Sprint("over ", i))
		if i == 2 {
			return i * 5
		}
	}
	return 0
}

func deferredRecover(innerFirst bool) {
	defer func() { fmt.Println("outer", recover()) }()
	defer func() {
		if innerFirst {
			defer recover()
		}
		defer func() { fmt.Println("inner", recover()) }()
		if !innerFirst {
			defer recover()
		}
		panic(3)
	}()
	panic(2)
}

func indirect() { fmt.Println("helper", helper()) }

func through(f func()) {
	defer func() { fmt.Println("direct", recover()) }()
	defer f()
	defer recover()
	panic(4)
}

func nilReceiver() {
	var c closer
	registered := false
	defer func() { fmt.Println("nil receiver", registered, recover() != nil) }()
	defer c.Close()
	registered = true
}

func main() {
	nilReceiver()
	deferredRecover(true)
	deferredRecover(false)
	through(indirect)
	through(func() { indirect() })
	l := &log{}
	fmt.Println(outer(l, false))
	fmt.Println(outer(l, true))
	fmt.Println(replaced(), again(), after())
	byInterface(l)
	fmt.Println(byValue(func() { recover() }))
	loop(l)
	fmt.Println(unnamed(map[int]int{1: 1, 2: 2, 3: 3}))
	get, a, b := shared()
	fmt.Println(get(), a, b)
	for i := range 6 {
		func() {
			defer func() { fmt.Println("left", recover()) }()
			fmt.Println(nested(i))
		}()
	}
	fmt.Println(nilPointer(), over(l), recover())
	done := make(chan string)
	go func() {
		defer func() { done <- fmt.Sprint("goroutine ", recover()) }()
		defer l.add("in goroutine")
		panic("there")
	}()
	fmt.Println(<-done)
	for _, line := range l.lines {
		fmt.Println(line)
	}
	defer fmt.Println("the end")
	defer func() { os.Stdout.WriteString("last recover " + fmt.Sprint(helper()) + "\n") }()
}
