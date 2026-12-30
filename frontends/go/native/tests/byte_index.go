package main

import "fmt"

func main() {
	bytesOfString("abc")
	s := "é!"
	fmt.Println(len(s), s[0], s[2])
}

func sum(b []byte) int {
	n := len(b)
	for _, v := range b {
		n += int(v)
	}
	return n
}
func inspect(dst, b []byte) int { copy(dst, b); return int(b[0]) + sum(b[1:]) }
func write(b []byte)            { (b[0]) = 'x'; b[1]++ }
func change(b []byte)           { write(b[:]) }
func ptr(b []byte) *byte        { return &b[0] }
func empty(b []byte) bool       { return b == nil }
func save(b []byte) []byte      { return b }
func overwrite(b []byte)        { copy(b, "z") }
func bytesOfString(s string) {
	dst := make([]byte, len(s))
	println(inspect(dst, []byte(s)), string(dst), empty([]byte("")))
	change([]byte(s))
	overwrite([]byte(s))
	*ptr([]byte(s)) = 'b'
	b := save([]byte(s))
	b[1] = 'c'
	println(s, string(b))
}
