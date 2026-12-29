package main

import "fmt"

func main() {
	a := [5]int{1, 2, 3}
	i := 0
	i, a[i] = 1, a[2]
	fmt.Println(i, a[0], a[1])
	a[0], a[0] = a[1], 1
	fmt.Println(a[0])
	old := []int{3, 4}
	view := old
	view, view[1] = []int{5, 6}, 7
	fmt.Println(old[1], view[1])
	s := a[1:3]
	s[0] += 5
	t := append(s, 8, 9)
	fmt.Println(a[1], a[3], len(s), len(t), cap(s))
	u := append(t[:2:2], 12)
	fmt.Println(u[2], a[3])
	dst := make([]int, 1, 6)
	dst = append(dst, t...)
	n := copy(dst[1:], dst[:4])
	fmt.Println(n, dst[0], dst[1], dst[2], dst[3], dst[4])
	m := make(map[string]int)
	m["a"]++
	m["b"] = 5
	x, ok := m["a"]
	delete(m, "a")
	y, missing := m["a"]
	fmt.Println(x, ok, y, missing, len(m))
	for key, value := range m {
		fmt.Println(key, value)
	}
	names := map[int]string{3: "three"}
	fmt.Println(names[3], names[4] == "")
	var empty []int
	var absent map[int]bool
	var fixed [3]int
	fmt.Println(empty == nil, absent == nil, len(empty), cap(empty), absent[1], fixed[2])
	empty = append(empty, 7)
	fmt.Println(empty != nil, empty[0])
	clear(empty)
	m["new"] = 3
	for key := range m {
		delete(m, key)
	}
	clear(names)
	fmt.Println(empty[0], len(m), len(names))
}
