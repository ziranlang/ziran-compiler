package main

import "fmt"

func add(a int32, b int32) int32 { return a + b }
func main() { fmt.Println(add(2147483647, 1)) }
