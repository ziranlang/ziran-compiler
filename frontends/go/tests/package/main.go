package main

import (
	"fmt"
	"strconv"
	"strings"
)

func main() {
	words := strings.Split(strings.TrimSpace("  blue,green  "), ",")
	label := strings.ToUpper(strings.Join(words, "/"))
	fmt.Println(label, strings.Contains(label, "GREEN"), strconv.Itoa(total), area(3, 4), ratio(7)/2)
}
