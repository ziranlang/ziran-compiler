package main

import "fmt"

type E struct { Code int }
func (e *E) Error() string { return "bad" }
func f(n int) (int, error) { if n > 1 { return 0, &E{Code: n} }; return n, nil }
func main() { _, err := f(3); if err != nil { fmt.Println(err.Error()) } }
