package main

type point struct{ x, y int }

func (p *point) move(d int) { p.x += d }
func (p point) sum() int    { return p.x + p.y }

type summer interface{ sum() int }

func two(n int) (int, string) {
	if n > 3 {
		return n, "big"
	}
	return -n, "small"
}

func safe(a []int, i int) (r int) {
	defer func() {
		if e := recover(); e != nil {
			r = -1
		}
	}()
	return a[i]
}

func gmap[T, U any](in []T, f func(T) U) []U {
	var out []U
	for _, v := range in {
		out = append(out, f(v))
	}
	return out
}

func main() {
	compareTexts()
	a := [3]int{1, 2, 3}
	b := a
	b[0] = 9
	println(a[0], b[0])
	p := point{1, 2}
	q := p
	q.move(5)
	var s summer = q
	println(p.sum(), q.sum(), s.sum())
	n, t := two(5)
	println(n, t)
	m := map[string]int{"a": 1}
	m["b"] += 4
	for k, v := range m {
		println(len(k), v > 0)
	}
	println(m["a"], m["b"])
	println(safe([]int{1}, 0), safe([]int{1}, 7))
	for _, v := range gmap([]int{1, 2}, func(i int) string { return "x" + string(rune('a'+i)) }) {
		println(v)
	}
	var i64 int64 = 9007199254740993
	println(i64, uint32(i64)*3, "héllo"[1])
	for i, r := range "hé!" {
		println(i, r)
	}
	switch v := any(p).(type) {
	case int:
		println("int")
	case point:
		println("point", v.y)
	}
}

// Texts of all short lengths that differ in one byte, or not at all.
func compareTexts() {
	wrong := 0
	for n := range 40 {
		a := make([]byte, n)
		for i := range a {
			a[i] = byte(200 - i*3)
		}
		if string(a) != string(append([]byte{}, a...)) {
			wrong++
		}
		for i := range a {
			b := append([]byte{}, a...)
			b[i]++
			x, y := string(a), string(b)
			if x == y || !(x < y) || y <= x || x[:i] != y[:i] || !(x[:i] < y) {
				wrong++
			}
		}
	}
	println("texts", wrong)
}
