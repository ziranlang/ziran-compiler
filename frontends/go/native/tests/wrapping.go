package main

import "fmt"

func next(v uint32) uint32 { return v*16777619 + 1 }
func main() { fmt.Println(next(2166136261)) }
