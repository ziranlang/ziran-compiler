package main

import "fmt"

func divide(a, b int) (int, int, bool) {
	if b == 0 {
		return 0, 0, false
	}
	return a / b, a % b, true
}
func forward(a int) (int, int, bool) { return divide(a, 5) }
func main() {
	a, b := 2, 7
	a, b = b, a
	q, r, ok := divide(a, b)
	fmt.Println(a, b, q, r, ok)
	q, _, ok = forward(11)
	fmt.Println(q, ok)
	_, _, valid := divide(1, 0)
	fmt.Println(valid)
	m := map[string]int{"item": 4}
	if v, found := m["item"]; found {
		fmt.Println(v)
	}
}
