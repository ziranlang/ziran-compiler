package main

import (
	"go/ast"
	"go/parser"
	"go/token"
	"go/types"
	"maps"
	"path/filepath"
	"strings"
)

// syscall clients often define wrappers for many more system calls than a
// program uses. Type-check those wrappers against the installed Go signatures.
// Keep these declarations out of item.files: they have no implementation on
// ZX, so reaching one must fail in gen.function, never emit a runtime call.
func (p *program) syscallSignatures(item *pkg) ([]*ast.File, error) {
	// These records and interfaces have no platform implementation of their
	// own. Use the declarations from the same toolchain as their callers.
	records := map[string]bool{
		"Utsname": true, "IfInfomsg": true, "RtAttr": true, "NetlinkRouteAttr": true,
		"Credential": true, "SysProcIDMap": true, "ProcAttr": true, "SysProcAttr": true,
		"Timeval": true, "Rusage": true, "WaitStatus": true,
		"Rlimit": true, "Conn": true, "RawConn": true, "Iovec": true, "Msghdr": true, "Dirent": true,
	}
	for _, suffix := range []string{"", "Inet4", "Inet6", "Unix", "Netlink", "Linklayer"} {
		records["Sockaddr"+suffix] = true
		records["RawSockaddr"+suffix] = true
	}
	records["RawSockaddrAny"], records["_Socklen"] = true, true
	known := maps.Clone(records)
	for _, file := range item.files {
		for _, d := range file.Decls {
			switch d := d.(type) {
			case *ast.FuncDecl:
				if d.Recv == nil {
					known[d.Name.Name] = true
				}
			case *ast.GenDecl:
				if d.Tok == token.TYPE {
					for _, spec := range d.Specs {
						known[spec.(*ast.TypeSpec).Name.Name] = true
					}
				}
			}
		}
	}
	files := append([]*ast.File(nil), item.files...)
	for _, name := range item.GoFiles {
		file, err := parser.ParseFile(p.fset, filepath.Join(item.Dir, name), nil, parser.SkipObjectResolution)
		if err != nil {
			return nil, err
		}
		var declarations, implemented []ast.Decl
		for _, d := range file.Decls {
			if group, ok := d.(*ast.GenDecl); ok {
				if selectSyscallData(group, records) {
					declarations = append(declarations, group)
				}
				continue
			}
			fn, ok := d.(*ast.FuncDecl)
			if ok && fn.Body != nil && socketAddressFunction(fn) {
				declarations = append(declarations, fn)
				implemented = append(implemented, fn)
				continue
			}
			if !ok || fn.Recv != nil || !fn.Name.IsExported() || known[fn.Name.Name] || fn.Type.TypeParams != nil {
				continue
			}
			if !localTypes(fn.Type.Params, known) || !localTypes(fn.Type.Results, known) {
				continue
			}
			fn.Body = nil
			declarations = append(declarations, fn)
		}
		if len(declarations) != 0 {
			// Only the address codecs have real bodies. Keep all signature-only
			// functions invisible to the code generator.
			if len(implemented) > 0 {
				item.files = append(item.files, &ast.File{Name: file.Name, Decls: implemented})
				for _, imp := range file.Imports {
					if imp.Path.Value == `"unsafe"` {
						declarations = append([]ast.Decl{&ast.GenDecl{Tok: token.IMPORT, Specs: []ast.Spec{imp}}}, declarations...)
						file.Imports = []*ast.ImportSpec{imp}
						break
					}
				}
			} else {
				file.Imports = nil
			}
			file.Decls = declarations
			files = append(files, file)
		}
	}
	return files, nil
}

// Use Go's own byte ordering, port validation, Unix name handling and
// address decoding. Only the calls that consume the raw buffers belong in C.
func socketAddressFunction(fn *ast.FuncDecl) bool {
	if fn.Recv != nil {
		return fn.Name.Name == "sockaddr"
	}
	switch fn.Name.Name {
	case "Bind", "Connect", "Recvfrom", "Sendto", "Getpeername", "Getsockname", "Accept", "Accept4", "anyToSockaddr":
		return true
	}
	return false
}

// Select only independent declarations. In particular, removing another
// constant from a group must never change the value of an iota expression.
func selectSyscallData(group *ast.GenDecl, records map[string]bool) bool {
	var specs []ast.Spec
	for _, spec := range group.Specs {
		switch x := spec.(type) {
		case *ast.TypeSpec:
			if records[x.Name.Name] {
				specs = append(specs, x)
			}
		case *ast.ValueSpec:
			if group.Tok != token.CONST || len(x.Names) != 1 || len(x.Values) != 1 || x.Type != nil {
				continue
			}
			if _, literal := x.Values[0].(*ast.BasicLit); !literal {
				continue
			}
			if x.Names[0].Name == "SOMAXCONN" || strings.HasPrefix(x.Names[0].Name, "SizeofSockaddr") {
				specs = append(specs, x)
				continue
			}
			prefix, _, ok := strings.Cut(x.Names[0].Name, "_")
			if !ok {
				continue
			}
			switch prefix {
			case "SYS", "MSG", "AF", "DT", "IPPROTO", "IPV6", "IP", "TCP", "IFF", "IFLA":
				specs = append(specs, x)
			}
		}
	}
	group.Specs = specs
	return len(specs) != 0
}

// Only use types already defined in the overlay or the Go universe. Importing
// the host runtime's internal packages would give these types new identities.
func localTypes(fields *ast.FieldList, known map[string]bool) bool {
	if fields == nil {
		return true
	}
	for _, field := range fields.List {
		valid := true
		ast.Inspect(field.Type, func(n ast.Node) bool {
			switch x := n.(type) {
			case *ast.SelectorExpr:
				valid = false
			case *ast.Ident:
				_, builtin := types.Universe.Lookup(x.Name).(*types.TypeName)
				valid = valid && (known[x.Name] || builtin)
			}
			return valid
		})
		if !valid {
			return false
		}
	}
	return true
}
