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
	checkDecode()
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

func checkDecode() {
	const full = `[{"key":"abcdefghijklmnopqrstuv","delta":-9223372036854775808,"Count":18446744073709551615,"Active":true,"labels":["one","two","three"],"Codes":[-1,0,3],"Flags":[false,true]},{"key":"","delta":0,"Count":0,"Active":false,"labels":[],"Codes":null,"Flags":[]}]`
	for _, raw := range []string{full, `[]`, `null`, ` [ { "Count": 1, "key":"😀", "labels":["a\nb"] } ] `, `[{"key":"old","key":"new"}]`, full + `!`, `[{"key":"escape\"","delta":4}]`} {
		b := []byte(raw)
		var dst []Entry
		err := json.Unmarshal(b, &dst)
		clear(b)
		out, e := json.Marshal(dst)
		if e != nil {
			panic(e)
		}
		fmt.Println(err != nil, string(out))
	}
	for i := 0; i < len(full); i++ {
		var v []Entry
		if json.Unmarshal([]byte(full[:i]), &v) == nil || v != nil {
			panic("invalid prefix")
		}
	}
	prior := []Entry{{Hidden: 9, private: "secret"}}
	if err := json.Unmarshal([]byte(full), &prior); err != nil {
		panic(err)
	}
	fmt.Println(prior[0].Hidden, prior[0].private)
	type Small struct {
		I int8
		U uint16
	}
	for _, raw := range []string{`[{"I":-128,"U":65535}]`, `[{"I":127,"U":0}]`, `[{"I":-129,"U":65536}]`, `[{"I":128,"U":1}]`, `[{"I":01,"U":1}]`, `[{"I":-0,"U":-1}]`, `[{"I":1,"U":18446744073709551616}]`} {
		var rows []Small
		err := json.Unmarshal([]byte(raw), &rows)
		b, e := json.Marshal(rows)
		if e != nil {
			panic(e)
		}
		fmt.Println(err != nil, string(b))
	}
	var nilPtr *[]Entry
	fmt.Println(json.Unmarshal([]byte(full), nilPtr) != nil)
}
