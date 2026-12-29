package main

import "fmt"

type Box struct { N int }
func bump(b *Box) { b.N++ }
func main() {
	b := Box{N: 1}
	bump(&b)
	fmt.Println(b.N)
}
