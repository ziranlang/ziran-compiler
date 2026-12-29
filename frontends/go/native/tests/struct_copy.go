package main

import "fmt"

type Pair struct { A int; B int }
func main() {
	x := Pair{A: 1, B: 2}
	y := x
	y.A = 9
	fmt.Println(x.A, y.A)
}
