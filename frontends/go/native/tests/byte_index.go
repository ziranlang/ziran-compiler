package main

import (
	"bytes"
	"fmt"
	"strings"
)

func main() {
	checkBytes()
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

// Include every offset in a word, adjacent equal bytes, embedded NULs,
// high bytes and a match immediately beyond the end of the input.
func checkBytes() {
	buf := []byte{0, 1, 0, 0, 0xff, 0x80, 0x7f, 0x81, 1, 0, 0xff, 0xfe, 0x80, 0, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0}
	for start := 0; start < 8; start++ {
		for end := start; end <= len(buf); end++ {
			b := buf[start:end]
			s := string(b)
			for c := 0; c < 256; c++ {
				first, count := -1, 0
				for i, x := range b {
					if x == byte(c) {
						if first < 0 {
							first = i
						}
						count++
					}
				}
				sep := []byte{byte(c)}
				if bytes.IndexByte(b, byte(c)) != first || strings.IndexByte(s, byte(c)) != first || bytes.Count(b, sep) != count || strings.Count(s, string(sep)) != count {
					panic("byte search mismatch")
				}
			}
		}
	}
}
