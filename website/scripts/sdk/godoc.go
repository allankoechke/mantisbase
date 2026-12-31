// godoc prints the exported API of one Go package as JSON.
// Usage: go run godoc.go <package directory>
package main

import (
	"bytes"
	"encoding/json"
	"fmt"
	"go/ast"
	"go/doc"
	"go/doc/comment"
	"go/format"
	"go/parser"
	"go/token"
	"os"
	"path/filepath"
	"strings"
)

type Member struct {
	Name      string `json:"name"`
	Kind      string `json:"kind"`
	Signature string `json:"signature"`
	Doc       string `json:"doc"`
	Markdown  bool   `json:"markdown"`
}

type Type struct {
	Name      string   `json:"name"`
	Kind      string   `json:"kind"`
	Signature string   `json:"signature"`
	Doc       string   `json:"doc"`
	Markdown  bool     `json:"markdown"`
	Members   []Member `json:"members"`
}

type Package struct {
	Package   string   `json:"package"`
	Doc       string   `json:"doc"`
	Markdown  bool     `json:"markdown"`
	Types     []Type   `json:"types"`
	Functions []Member `json:"functions"`
}

var (
	fset = token.NewFileSet()
	pkg  *doc.Package
)

func render(n any) string {
	var b bytes.Buffer
	if err := format.Node(&b, fset, n); err != nil {
		fail(err)
	}
	return b.String()
}

func md(text string) string {
	if text == "" {
		return ""
	}
	p := pkg.Printer()
	p.HeadingLevel = 4
	p.HeadingID = func(*comment.Heading) string { return "" }
	p.DocLinkURL = func(*comment.DocLink) string { return "" }
	return strings.TrimSpace(string(p.Markdown(pkg.Parser().Parse(text))))
}

func fn(f *doc.Func, kind string) Member {
	decl := *f.Decl
	decl.Doc, decl.Body = nil, nil
	return Member{f.Name, kind, render(&decl), md(f.Doc), true}
}

func values(vs []*doc.Value, kind string) []Member {
	out := []Member{}
	for _, v := range vs {
		decl := *v.Decl
		decl.Doc = nil
		out = append(out, Member{strings.Join(v.Names, ", "), kind, render(&decl), md(v.Doc), true})
	}
	return out
}

func fail(err error) {
	fmt.Fprintln(os.Stderr, err)
	os.Exit(1)
}

func main() {
	if len(os.Args) != 2 {
		fail(fmt.Errorf("usage: godoc <dir>"))
	}
	paths, _ := filepath.Glob(filepath.Join(os.Args[1], "*.go"))
	var files []*ast.File
	for _, p := range paths {
		if strings.HasSuffix(p, "_test.go") {
			continue
		}
		f, err := parser.ParseFile(fset, p, nil, parser.ParseComments)
		if err != nil {
			fail(err)
		}
		files = append(files, f)
	}
	if len(files) == 0 {
		fail(fmt.Errorf("no Go files in %s", os.Args[1]))
	}
	var err error
	if pkg, err = doc.NewFromFiles(fset, files, files[0].Name.Name); err != nil {
		fail(err)
	}

	out := Package{Package: pkg.Name, Doc: md(pkg.Doc), Markdown: true, Types: []Type{}}
	out.Functions = append(values(pkg.Consts, "constant"), values(pkg.Vars, "variable")...)
	for _, f := range pkg.Funcs {
		out.Functions = append(out.Functions, fn(f, "function"))
	}
	for _, t := range pkg.Types {
		decl := *t.Decl
		decl.Doc = nil
		members := append(values(t.Consts, "constant"), values(t.Vars, "variable")...)
		for _, f := range t.Funcs {
			members = append(members, fn(f, "constructor"))
		}
		for _, m := range t.Methods {
			members = append(members, fn(m, "method"))
		}
		out.Types = append(out.Types, Type{t.Name, "type", render(&decl), md(t.Doc), true, members})
	}
	if err := json.NewEncoder(os.Stdout).Encode(out); err != nil {
		fail(err)
	}
}
