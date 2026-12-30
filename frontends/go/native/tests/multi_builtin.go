package main

var calls int

func bytes() ([]byte, byte, byte)             { calls++; return []byte{1}, 2, 3 }
func text(b []byte) ([]byte, string)          { calls++; return b, "abc" }
func remove(m map[int]int) (map[int]int, int) { calls++; return m, calls }
func delayed(m map[int]int) {
	defer delete(remove(m))
	println(calls, len(m))
}

func components() (float64, float64)      { return 4, 5 }
func pair() (int, bool)                   { return calls, true }
func pi[T ~complex64 | ~complex128]() T   { return T(3.14) }
func realZero[T ~float64]() T             { return T(0 + 0i) }
func yieldPair(yield func(int, int) bool) { yield(0, 9) }

func main() {
	b := append(bytes())
	println(calls, len(b), b[2])
	n := copy(text(b))
	println(n, string(b), calls)
	m := map[int]int{3: 33}
	delayed(m)
	println(pair())
	println(len(m), complex(components()) == 4+5i)
	println(pi[complex64]() == 3.14, pi[complex128]() == 3.14, realZero[float64]() == 0)
	i := 1
	a := []int{3, 4}
	for i, a[i] = range yieldPair {
	}
	println(i, a[0], a[1])
	for a[0], i = range a {
		break
	}
	println(a[0], i)
}
