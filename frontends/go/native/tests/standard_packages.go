package main

import (
	"bufio"
	"bytes"
	"crypto/ed25519"
	"crypto/hmac"
	"crypto/sha256"
	"encoding/base64"
	"encoding/binary"
	"encoding/hex"
	"encoding/json"
	"errors"
	"fmt"
	"regexp"
	"slices"
	"sort"
	"strconv"
	"strings"
	"text/tabwriter"
	"os"
	"time"
)

type person struct {
	Name  string            `json:"name"`
	Age   int               `json:"age,omitempty"`
	Tags  []string          `json:"tags"`
	Extra map[string]any    `json:"extra"`
	When  time.Time         `json:"when"`
	Next  *person           `json:"next,omitempty"`
}

func main() {
	p := person{"Ann <b>", 0, []string{"a", "b"}, map[string]any{"z": 1.5, "a": nil, "l": []int{1, 2}}, time.Unix(1700000000, 5).UTC(), &person{Name: "x"}}
	b, err := json.Marshal(p)
	fmt.Println(string(b), err)
	var q person
	fmt.Println(json.Unmarshal(b, &q), q.Name, q.Extra, q.When, q.Next.Name)
	fmt.Println(json.Unmarshal([]byte(`{"age":"x"}`), &q))
	var v any
	fmt.Println(json.Unmarshal([]byte(`{"a":[1,2,{"b":null}],"c":"\u00e9"}`), &v), v)
	sum := sha256.Sum256([]byte("hello"))
	fmt.Println(hex.EncodeToString(sum[:]))
	m := hmac.New(sha256.New, []byte("key"))
	m.Write([]byte("msg"))
	fmt.Println(base64.StdEncoding.EncodeToString(m.Sum(nil)))
	key := ed25519.NewKeyFromSeed(sum[:])
	sig := ed25519.Sign(key, []byte("message"))
	fmt.Println(hex.EncodeToString(sig), ed25519.Verify(key.Public().(ed25519.PublicKey), []byte("message"), sig))
	re := regexp.MustCompile(`(\w+)@(\w+)\.com`)
	fmt.Println(re.FindAllStringSubmatch("bob@example.com, eve@test.com", -1), re.ReplaceAllString("bob@example.com", "$2"))
	xs := []string{"pear", "apple", "fig"}
	sort.Strings(xs)
	slices.SortFunc(xs, func(a, b string) int { return len(a) - len(b) })
	fmt.Println(xs, slices.Index(xs, "pear"))
	fmt.Println(strconv.ParseFloat("1e400", 64))
	fmt.Println(strconv.Atoi("12x"))
	fmt.Printf("%08.3f|%-6s|%+d|%x|%q|%v|%#v|%5t|%e\n", 3.14159, "ab", 5, "hi", 'x', []byte{1}, p.Tags, true, 12345.678)
	w := tabwriter.NewWriter(os.Stdout, 0, 8, 1, ' ', 0)
	fmt.Fprintln(w, "a\tb\tc")
	fmt.Fprintln(w, "aaa\tbbbb\tc")
	w.Flush()
	s := bufio.NewScanner(strings.NewReader("one two\nthree"))
	s.Split(bufio.ScanWords)
	for s.Scan() {
		fmt.Print(s.Text(), ";")
	}
	fmt.Println()
	var buf bytes.Buffer
	binary.Write(&buf, binary.BigEndian, struct {
		A uint16
		B int32
	}{1, -2})
	fmt.Println(buf.Bytes(), errors.Is(fmt.Errorf("wrap: %w", os.ErrNotExist), os.ErrNotExist))
	t, err := time.Parse(time.RFC3339, "2026-12-29T10:11:12Z")
	fmt.Println(t.Add(36*time.Hour).Format("Mon Jan 2 2006 15:04"), err, t.YearDay(), 90*time.Minute)
	var e *json.SyntaxError
	fmt.Println(errors.As(json.Unmarshal([]byte("{"), &v), &e), e)
}
