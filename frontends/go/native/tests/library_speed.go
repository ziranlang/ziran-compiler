package main

import (
	"crypto/ed25519"
	"crypto/sha256"
	"encoding/hex"
	"encoding/json"
	"fmt"
	"os"
	"sort"
	"strings"
	"time"
)

type row struct {
	ID    string   `json:"id"`
	Size  int64    `json:"size"`
	Names []string `json:"names"`
	Hash  string   `json:"hash"`
}

func timed(name string, f func() int) {
	best := time.Hour
	n := 0
	for range 5 {
		start := time.Now()
		n = f()
		best = min(best, time.Since(start))
	}
	fmt.Println(name, n)
	fmt.Fprintf(os.Stderr, "%-10s %8.2f ms\n", name, float64(best.Microseconds())/1000)
}

func main() {
	block := make([]byte, 1<<20)
	timed("sha256", func() int { s := sha256.Sum256(block); return int(s[0]) })
	key := ed25519.NewKeyFromSeed(block[:32])
	pub := key.Public().(ed25519.PublicKey)
	timed("ed25519", func() int {
		n := 0
		for i := range 20 {
			m := []byte{byte(i)}
			if ed25519.Verify(pub, m, ed25519.Sign(key, m)) {
				n++
			}
		}
		return n
	})
	var rows []row
	for i := range 1000 {
		h := sha256.Sum256([]byte{byte(i)})
		rows = append(rows, row{fmt.Sprintf("row-%d", i), int64(i) << 20, []string{"a", "bcd"}, hex.EncodeToString(h[:])})
	}
	var data []byte
	timed("marshal", func() int {
		var err error
		data, err = json.Marshal(rows)
		if err != nil {
			panic(err)
		}
		return len(data)
	})
	var decoded []row
	timed("unmarshal", func() int {
		var r []row
		if err := json.Unmarshal(data, &r); err != nil {
			panic(err)
		}
		decoded = r
		return len(r)
	})
	// Check all fields outside the timed region. Equal lengths alone can hide
	// a broken field lookup, string conversion or pointer assignment.
	if len(decoded) != len(rows) {
		panic("JSON row count")
	}
	for i, want := range rows {
		got := decoded[i]
		if got.ID != want.ID || got.Size != want.Size || got.Hash != want.Hash || len(got.Names) != len(want.Names) {
			panic("JSON row mismatch")
		}
		for j, name := range want.Names {
			if got.Names[j] != name {
				panic("JSON name mismatch")
			}
		}
	}
	timed("map", func() int {
		m := map[string]int{}
		for i := range 50000 {
			m[rows[i%1000].Hash[:8+i%40]] += i
		}
		return len(m)
	})
	timed("intmap", func() int {
		m := map[int]int{}
		for i := range 200000 {
			m[i*7919%50021] += i
		}
		return len(m)
	})
	timed("sort", func() int {
		x := make([]string, 0, 20000)
		for i := range 20000 {
			x = append(x, rows[i%1000].Hash[i%20:])
		}
		sort.Strings(x)
		return len(x[0])
	})
	timed("strings", func() int {
		var b strings.Builder
		for i := range 50000 {
			b.WriteString(strings.ToUpper(rows[i%1000].ID))
			b.WriteByte(',')
		}
		return len(strings.Split(b.String(), ","))
	})
	timed("chan", func() int {
		c := make(chan int)
		go func() {
			for i := range 100000 {
				c <- i
			}
			close(c)
		}()
		n := 0
		for v := range c {
			n += v
		}
		return n
	})
	timed("sprintf", func() int {
		n := 0
		for i := range 30000 {
			n += len(fmt.Sprintf("%d %s %v", i, "x", 1.5))
		}
		return n
	})
}
