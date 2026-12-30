package main

import (
	"go/ast"
	"go/parser"
	"go/token"
	"go/types"
	"path/filepath"
)

// syscall clients often define wrappers for many more system calls than a
// program uses. Type-check those wrappers against the installed Go signatures.
// Keep these declarations out of item.files: they have no implementation on
// ZX, so reaching one must fail in gen.function, never emit a runtime call.
func (p *program) syscallSignatures(item *pkg) ([]*ast.File, error) {
	known := make(map[string]bool)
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
		var declarations []ast.Decl
		for _, d := range file.Decls {
			fn, ok := d.(*ast.FuncDecl)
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
			file.Decls, file.Imports = declarations, nil
			files = append(files, file)
		}
	}
	return files, nil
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
