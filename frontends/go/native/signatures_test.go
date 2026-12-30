package main

import (
	"go/token"
	"os"
	"path/filepath"
	"strings"
	"testing"
)

// An unused system wrapper must type-check, but the compiler must still
// reject a program that would actually need the unsupported operation.
func TestSystemCallReachability(t *testing.T) {
	for _, test := range []struct{ call, failure string }{
		{"", ""},
		{"if false { pid() }", ""},
		{"if true {} else { pid() }", ""},
		{"if pid(); false {}", "syscall.Getpgrp has no source"},
		{"pid()", "syscall.Getpgrp has no source"},
	} {
		dir := t.TempDir()
		source := `package main
import "syscall"
func pid() int { return syscall.Getpgrp() }
func main() { ` + test.call + ` }
`
		if err := os.WriteFile(filepath.Join(dir, "main.go"), []byte(source), 0600); err != nil {
			t.Fatal(err)
		}
		p := &program{fset: token.NewFileSet(), packages: map[string]*pkg{}, overlay: "std"}
		if err := p.load(dir, []string{"main.go"}); err != nil {
			t.Fatal(err)
		}
		func() {
			defer func() {
				problem := recover()
				if test.failure == "" && problem == nil {
					return
				}
				if got, ok := problem.(failure); !ok || test.failure == "" || !strings.Contains(got.why, test.failure) {
					t.Fatalf("call %q: got %v, want %q", test.call, problem, test.failure)
				}
				pos := p.fset.Position(problem.(failure).pos)
				if filepath.Base(pos.Filename) != "main.go" || pos.Line != 3 {
					t.Fatalf("call %q: expected reference in main.go line 3, got %v", test.call, pos)
				}
			}()
			compile(p, p.packages["command-line-arguments"], "")
		}()
	}
}
