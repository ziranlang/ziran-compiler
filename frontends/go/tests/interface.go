package main

import "fmt"

type Reader interface{ Value() int }
type Box struct{ X int }

func (b Box) Value() int { return b.X }
func read(r Reader) int  { return r.Value() }
func main() {
	z := 3.5i
	fmt.Println(read(Box{X: 7}), imag(z))
}
