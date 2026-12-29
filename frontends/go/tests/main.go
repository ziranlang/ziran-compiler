package main

import "fmt"

const limit = 8

func sum(a, b int) int {
	var total int
	for i := a; i <= b; i++ {
		if i%2 == 0 {
			continue
		}
		total += i
	}
	return total
}
func main() {
	n := sum(1, limit)
	if n > 10 && n != 17 {
		fmt.Println("sum", n, -7/2, 2+3*4)
	} else {
		fmt.Println("unexpected")
	}
}
