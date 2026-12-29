// Package weak keeps its values alive, because nothing is collected yet.
package weak

type Pointer[T any] struct{ p *T }

func Make[T any](p *T) Pointer[T] { return Pointer[T]{p} }
func (p Pointer[T]) Value() *T    { return p.p }
