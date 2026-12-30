package main

import (
	"bytes"
	"go/token"
	"os"
	"path/filepath"
	"testing"
)

func TestReadOnlyByteArguments(t *testing.T) {
	dir := t.TempDir()
	source := `package main
func count(b []byte) int { return len(b)+int(b[0]) }
func read(dst,b []byte) int { copy(dst,b); return count(b[1:]) }
func write(b []byte) { (b[0])++ }
func change(b []byte) { write(b[1:]) }
func retain(b []byte) *byte { return &b[0] }
func store(b []byte) []byte { return b[:] }
func main() {
    s:="hello"
    println(read([]byte(s),[]byte(s)))
    change([]byte(s))
    println(*retain([]byte(s)),len(store([]byte(s))))
}`
	if err := os.WriteFile(filepath.Join(dir, "main.go"), []byte(source), 0600); err != nil {
		t.Fatal(err)
	}
	p := &program{fset: token.NewFileSet(), packages: map[string]*pkg{}, overlay: "std"}
	if err := p.load(dir, []string{"main.go"}); err != nil {
		t.Fatal(err)
	}
	code := compile(p, p.packages["command-line-arguments"], "")
	// Only the second argument of read can borrow the immutable bytes.
	if n := bytes.Count(code, []byte("go_bytes_of_text(")); n != 4 {
		t.Fatalf("got %d string copies, want 4", n)
	}
}
