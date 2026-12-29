package main

import "fmt"

func main() {
	a٣ := 0b10_10 + 0o7_1 + 0x1_e + 1
	fmt.Println(a٣, 1.25e1, 0x1.8p+2, int('π'))
	fmt.Println('\101', '\x42', '\u0043', '\U0001F984', '\n', `raw "text"`, "a\tb")
}
