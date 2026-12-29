package main

import (
	m "math"
	text "strings"
)

var total int

func init()             { total = len(text.Repeat("abc", 3)) }
func init()             { total++ }
func area(x, y int) int { return int(m.Sqrt(float64(x*x + y*y))) }
