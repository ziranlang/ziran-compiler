package main

import "fmt"

type Item struct { Name string; Units int64 }
func main() {
	items := []Item{{"a", 1}, {"b", 2}}
	for _, it := range items { it.Units = 5 }
	fmt.Println(items[1].Units, len(items))
}
