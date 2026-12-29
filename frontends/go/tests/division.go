package main

import (
	"fmt"
	"math"
)

func half(x float64) float64 { return x / 2 }
func main() {
	n := 7
	f := 7.0
	var y float64 = 3
	fmt.Println(n/2, f/2, half(5)/2, y/2, float64(n)/2, 7/2.0, math.Sqrt(25)/2)
	{
		f := 7
		fmt.Println(f / 2)
	}
	f /= 2
	n /= 2
	n %= 2
	fmt.Println(f, n, -7/2, -7%2, (1.0+4)/2, 0x1e/4)
}
