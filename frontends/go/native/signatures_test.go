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
		{"raw()", "unsupported Linux syscall.Syscall6 trap 123"},
		{"dynamic(123)", "syscall.Syscall6 has no source"},
	} {
		dir := t.TempDir()
		source := `package main
import "syscall"
func pid() int { return syscall.Getpgrp() }
func raw() { syscall.Syscall6(123, 0, 0, 0, 0, 0, 0) }
func dynamic(n uintptr) { syscall.Syscall6(n, 0, 0, 0, 0, 0, 0) }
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
				line := 3
				if test.call == "raw()" {
					line = 4
				}
				if test.call == "dynamic(123)" {
					line = 5
				}
				if filepath.Base(pos.Filename) != "main.go" || pos.Line != line {
					t.Fatalf("call %q: expected reference in main.go line %d, got %v", test.call, line, pos)
				}
			}()
			compile(p, p.packages["command-line-arguments"], "")
		}()
	}
}
