// Command gonative compiles a Go program to one C99 file for Ziran's C path.
//
// Go's own parser and type checker decide what the program means. This command
// only lowers the checked syntax, so types, constants and overload-free name
// resolution follow the Go specification. Functions are emitted on demand,
// starting from main, and a construct without a lowering is an error only when
// the program can reach it.
package main

import (
	"bytes"
	"encoding/json"
	"errors"
	"flag"
	"fmt"
	"go/ast"
	"go/parser"
	"go/token"
	"go/types"
	"io"
	"os"
	"os/exec"
	"path/filepath"
	"slices"
	"strings"
)

// Source files are chosen for a 64-bit little-endian target whose math and
// crypto packages are written in Go. No machine code of that target is used.
var listEnv = []string{"GOOS=linux", "GOARCH=mips64le", "CGO_ENABLED=0", "GOWORK=off"}

var sizes = &types.StdSizes{WordSize: 8, MaxAlign: 8}

const listTags = "purego,math_big_pure_go"

type listed struct {
	ImportPath, Dir, Name string
	GoFiles               []string
	ImportMap             map[string]string
	Standard              bool
	Error                 *struct{ Err string }
}

type pkg struct {
	listed
	files []*ast.File
	types *types.Package
	info  *types.Info
	wrong []types.Error
}

type program struct {
	fset     *token.FileSet
	packages map[string]*pkg
	order    []*pkg
	overlay  string
}

// A failure is a source construct that this command cannot lower.
type failure struct {
	pos token.Pos
	why string
}

func list(dir string, args []string) ([]listed, error) {
	command := exec.Command("go", append([]string{"list", "-deps", "-json=ImportPath,Dir,Name,GoFiles,ImportMap,Standard,Error", "-tags", listTags}, args...)...)
	command.Dir = dir
	command.Env = append(os.Environ(), listEnv...)
	var problems bytes.Buffer
	command.Stderr = &problems
	data, err := command.Output()
	if err != nil {
		return nil, errors.New(strings.TrimSpace(problems.String()))
	}
	var result []listed
	for decoder := json.NewDecoder(bytes.NewReader(data)); ; {
		var item listed
		if err := decoder.Decode(&item); err == io.EOF {
			return result, nil
		} else if err != nil {
			return nil, err
		}
		if item.Error != nil {
			return nil, errors.New(item.Error.Err)
		}
		result = append(result, item)
	}
}

// replaced reports whether PATH has a version written for this runtime.
func (p *program) replaced(path string) []string {
	files, _ := filepath.Glob(filepath.Join(p.overlay, path, "*.go"))
	return files
}

func (p *program) load(dir string, args []string) error {
	items, err := list(dir, args)
	if err != nil {
		return err
	}
	// A replacement may import packages that the original did not.
	known := map[string]bool{}
	for _, item := range items {
		known[item.ImportPath] = true
	}
	extra := []string{}
	for _, path := range []string{"runtime", "strconv"} {
		if !known[path] {
			known[path] = true
			extra = append(extra, path)
		}
	}
	for _, item := range items {
		for _, file := range p.replaced(item.ImportPath) {
			parsed, err := parser.ParseFile(token.NewFileSet(), file, nil, parser.ImportsOnly)
			if err != nil {
				return err
			}
			for _, spec := range parsed.Imports {
				if path := strings.Trim(spec.Path.Value, `"`); !known[path] && path != "unsafe" {
					known[path] = true
					extra = append(extra, path)
				}
			}
		}
	}
	if len(extra) > 0 {
		more, err := list(dir, extra)
		if err != nil {
			return err
		}
		items = append(items, more...)
	}
	for _, item := range items {
		if p.packages[item.ImportPath] == nil && item.ImportPath != "unsafe" {
			p.packages[item.ImportPath] = &pkg{listed: item}
		}
	}
	for _, item := range items {
		if item.ImportPath != "unsafe" {
			if _, err := p.check(item.ImportPath); err != nil {
				return err
			}
		}
	}
	return nil
}

type importer struct {
	p    *program
	from *pkg
}

func (i importer) Import(path string) (*types.Package, error) {
	if path == "unsafe" {
		return types.Unsafe, nil
	}
	if mapped, ok := i.from.ImportMap[path]; ok {
		path = mapped
	}
	return i.p.check(path)
}

// check type-checks one package after the packages it imports.
func (p *program) check(path string) (*types.Package, error) {
	item := p.packages[path]
	if item == nil {
		return nil, fmt.Errorf("package %s was not listed", path)
	}
	if item.types != nil {
		return item.types, nil
	}
	files := p.replaced(path)
	edwards := item.Standard && path == "crypto/internal/fips140/edwards25519"
	if files == nil || edwards || item.Standard && (path == "os" || path == "internal/syscall/unix" || path == "net") {
		for _, name := range item.GoFiles {
			// Keep the installed toolchain's directory traversal, symlink
			// resolution and inode comparisons. Only the descriptor operations
			// underneath them depend on the C99 file space.
			if item.Standard && path == "os" {
				switch name {
				case "types.go", "types_unix.go", "stat.go", "stat_linux.go",
					"error.go", "error_errno.go", "dir.go", "dir_unix.go", "dirent_linux.go", "removeall_at.go", "pipe2_unix.go",
					"path.go", "path_unix.go", "root.go", "root_unix.go", "root_openat.go",
					"root_nonwindows.go", "eloop_other.go", "tempfile.go", "exec.go", "exec_posix.go", "exec_linux.go", "exec_unix.go":
				default:
					continue
				}
			}
			if item.Standard && path == "internal/syscall/unix" && (name == "at.go" || name == "fchmodat_linux.go") {
				continue
			}
			if !filepath.IsAbs(name) {
				name = filepath.Join(item.Dir, name)
			}
			files = append(files, name)
		}
	}
	for _, name := range files {
		file, err := parser.ParseFile(p.fset, name, nil, parser.SkipObjectResolution|parser.ParseComments)
		if err != nil {
			return nil, err
		}
		// Keep Go's implementation for single-use public keys. The overlay
		// shares its point operations and fixed-base tables for repeated keys.
		if edwards && filepath.Base(name) == "scalarmult.go" {
			for _, d := range file.Decls {
				if fn, ok := d.(*ast.FuncDecl); ok && fn.Recv != nil && fn.Name.Name == "VarTimeDoubleScalarBaseMult" {
					fn.Name.Name = "singleUseDoubleScalarBaseMult"
				}
			}
		}
		// C99 process descriptors use PIDs. Keep the toolchain's PID signal
		// checks and substitute only the entry points that require pidfds.
		if item.Standard && path == "os" && filepath.Base(name) == "exec_unix.go" {
			file.Decls = slices.DeleteFunc(file.Decls, func(d ast.Decl) bool {
				fn, ok := d.(*ast.FuncDecl)
				return ok && (fn.Name.Name == "findProcess" || fn.Name.Name == "signal" || fn.Name.Name == "wait")
			})
		}
		if item.Standard && path == "os" && filepath.Base(name) == "exec_posix.go" {
			file.Decls = slices.DeleteFunc(file.Decls, func(d ast.Decl) bool {
				fn, ok := d.(*ast.FuncDecl)
				return ok && fn.Name.Name == "startProcess"
			})
		}
		// The C99 host exposes getifaddrs, not Linux netlink messages.
		if item.Standard && path == "net" && filepath.Base(name) == "interface_linux.go" {
			file.Decls = slices.DeleteFunc(file.Decls, func(d ast.Decl) bool {
				fn, ok := d.(*ast.FuncDecl)
				return ok && fn.Recv == nil && (fn.Name.Name == "interfaceAddrTable" || fn.Name.Name == "interfaceTable")
			})
		}
		item.files = append(item.files, file)
	}
	item.info = &types.Info{
		Types: map[ast.Expr]types.TypeAndValue{}, Defs: map[*ast.Ident]types.Object{},
		Uses: map[*ast.Ident]types.Object{}, Implicits: map[ast.Node]types.Object{},
		Selections: map[*ast.SelectorExpr]*types.Selection{}, Instances: map[*ast.Ident]types.Instance{},
	}
	var first error
	conf := types.Config{
		Importer: importer{p, item}, Sizes: sizes,
		IgnoreFuncBodies: false, FakeImportC: true,
		Error: func(err error) {
			// A standard function that uses something the replaced
			// packages lack fails only when the program reaches it.
			if wrong, ok := err.(types.Error); ok && item.Standard {
				item.wrong = append(item.wrong, wrong)
			} else if first == nil {
				first = err
			}
		},
	}
	name := path
	if item.Name == "main" {
		name = "main"
	}
	sources := item.files
	if item.Standard && path == "syscall" {
		var err error
		sources, err = p.syscallSignatures(item)
		if err != nil {
			return nil, err
		}
	}
	checked, _ := conf.Check(name, p.fset, sources, item.info)
	if first != nil {
		return nil, first
	}
	item.types = checked
	p.order = append(p.order, item)
	return checked, nil
}

func run() (err error) {
	output := flag.String("o", "", "C file to write")
	root := flag.String("root", "", "directory with runtime.h and std")
	flag.Parse()
	if flag.NArg() == 0 || *output == "" || *root == "" {
		return errors.New("usage: gonative -root DIR -o FILE.c PACKAGE-OR-FILES")
	}
	args, dir := flag.Args(), "."
	if strings.HasSuffix(args[0], ".go") {
		dir = filepath.Dir(args[0])
		for i := range args {
			if args[i], err = filepath.Abs(args[i]); err != nil {
				return err
			}
		}
	} else if info, e := os.Stat(args[0]); e == nil && info.IsDir() {
		dir, args = args[0], []string{"."}
	}
	p := &program{fset: token.NewFileSet(), packages: map[string]*pkg{}, overlay: filepath.Join(*root, "std")}
	if err := p.load(dir, args); err != nil {
		return err
	}
	var main *pkg
	for _, item := range p.order {
		if item.Name == "main" {
			main = item
		}
	}
	if main == nil {
		return errors.New("no main package")
	}
	defer func() {
		switch caught := recover().(type) {
		case nil:
		case failure:
			err = fmt.Errorf("%s: Go: %s", p.fset.Position(caught.pos), caught.why)
		default:
			panic(caught)
		}
	}()
	header, err := os.ReadFile(filepath.Join(*root, "runtime.h"))
	if err != nil {
		return err
	}
	text := string(header)
	for _, name := range []string{"heap.h", "netpoll.h", "json.h"} {
		part, err := os.ReadFile(filepath.Join(*root, name))
		if err != nil {
			return err
		}
		text = strings.Replace(text, "#include \""+name+"\"\n", string(part), 1)
	}
	return os.WriteFile(*output, compile(p, main, text), 0o644)
}

func main() {
	if err := run(); err != nil {
		fmt.Fprintln(os.Stderr, err)
		os.Exit(1)
	}
}
