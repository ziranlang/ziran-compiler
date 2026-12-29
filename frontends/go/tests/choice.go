package main

import "fmt"

func score(n int) int {
	total := 0
	switch k := n % 5; k {
	case 0, 1:
		total += 10
		fallthrough
	case 2:
		total += 2
	default:
		total = -1
	}
	return total
}
func main() {
	fmt.Println(score(5), score(6), score(7), score(8))
}
