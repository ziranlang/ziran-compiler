package main

import (
	"encoding/json"
	"fmt"
)

type Entry struct {
	Key     string `json:"key"`
	N       int64  `json:"delta"`
	Count   uint64
	Active  bool
	Words   []string `json:"labels"`
	Codes   []int
	Flags   []bool
	Hidden  int `json:"-"`
	private string
}

type Coded struct{ A string }

func (c Coded) MarshalJSON() ([]byte, error) { return []byte(`"custom"`), nil }

type Options struct {
	Value int `json:",omitempty"`
}

func main() {
	var rows []Entry
	for _, batch := range [][]Entry{nil, {}, {{Key: "<>&\u2028\u2029\n\x00\xff", N: -1 << 63, Count: 1<<64 - 1, Active: true, Words: []string{"", "a\"b", "😀", "\\"}, Codes: []int{-1, 2}, Flags: []bool{true, false}}, {Words: []string{}, Hidden: 3, private: "ignored"}, {Key: "abc"}}} {
		b, err := json.Marshal(batch)
		if err != nil {
			panic(err)
		}
		fmt.Println(string(b))
		rows = batch
	}
	b, err := json.Marshal(rows[0])
	if err != nil {
		panic(err)
	}
	fmt.Println(string(b))
	b, err = json.Marshal([]Coded{{"a"}})
	if err != nil {
		panic(err)
	}
	fmt.Println(string(b))
	b, err = json.Marshal(struct{ Data []byte }{[]byte{1, 2, 255}})
	if err != nil {
		panic(err)
	}
	fmt.Println(string(b))
	b, err = json.Marshal(Options{})
	if err != nil {
		panic(err)
	}
	fmt.Println(string(b))
}
