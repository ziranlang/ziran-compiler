package main

import "fmt"

func show(v any) {
	switch x := v.(type) {
	case int:
		fmt.Println(x + 2)
	case string:
		fmt.Println(x + "!")
	default:
		fmt.Println("other")
	}
}
func main() {
	var a any = 5
	defer fmt.Println(a.(int))
	show(a)
	show("hello")
	n := 3
again:
	n--
	if n > 0 {
		goto again
	}
	fmt.Println(n)
}
