package unique

type Handle[T comparable] struct{ value *T }

func (h Handle[T]) Value() T { return *h.value }

var made = map[any]any{}

func Make[T comparable](v T) Handle[T] {
	if old, ok := made[v]; ok {
		return Handle[T]{old.(*T)}
	}
	p := new(T)
	*p = v
	made[v] = p
	return Handle[T]{p}
}
