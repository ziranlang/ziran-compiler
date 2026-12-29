package main

import "fmt"

func send(c chan int, n int) { c <- n + 1 }
func main() {
	c := make(chan int, 2)
	go send(c, 41)
	result := <-c
	c <- result * 2
	select {
	case n := <-c:
		fmt.Println(n)
	default:
		fmt.Println("empty")
	}
}
