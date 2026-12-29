// Package atomic needs no locked instructions: goroutines share one thread
// and are never interrupted between two of these operations.
package atomic

import "unsafe"

type number interface {
	~int32 | ~int64 | ~uint32 | ~uint64 | ~uintptr
}

func add[T number](p *T, d T) T { *p += d; return *p }
func swap[T any](p *T, v T) T   { old := *p; *p = v; return old }
func cas[T comparable](p *T, old, v T) bool {
	if *p != old {
		return false
	}
	*p = v
	return true
}
func and[T number](p *T, m T) T { old := *p; *p &= m; return old }
func or[T number](p *T, m T) T  { old := *p; *p |= m; return old }

func LoadInt32(p *int32) int32                        { return *p }
func StoreInt32(p *int32, v int32)                    { *p = v }
func AddInt32(p *int32, d int32) int32                { return add(p, d) }
func SwapInt32(p *int32, v int32) int32               { return swap(p, v) }
func CompareAndSwapInt32(p *int32, old, v int32) bool { return cas(p, old, v) }
func AndInt32(p *int32, m int32) int32                { return and(p, m) }
func OrInt32(p *int32, m int32) int32                 { return or(p, m) }

type Int32 struct{ v int32 }

func (x *Int32) Load() int32                      { return x.v }
func (x *Int32) Store(v int32)                    { x.v = v }
func (x *Int32) Add(d int32) int32                { return add(&x.v, d) }
func (x *Int32) Swap(v int32) int32               { return swap(&x.v, v) }
func (x *Int32) CompareAndSwap(old, v int32) bool { return cas(&x.v, old, v) }
func (x *Int32) And(m int32) int32                { return and(&x.v, m) }
func (x *Int32) Or(m int32) int32                 { return or(&x.v, m) }

func LoadInt64(p *int64) int64                        { return *p }
func StoreInt64(p *int64, v int64)                    { *p = v }
func AddInt64(p *int64, d int64) int64                { return add(p, d) }
func SwapInt64(p *int64, v int64) int64               { return swap(p, v) }
func CompareAndSwapInt64(p *int64, old, v int64) bool { return cas(p, old, v) }
func AndInt64(p *int64, m int64) int64                { return and(p, m) }
func OrInt64(p *int64, m int64) int64                 { return or(p, m) }

type Int64 struct{ v int64 }

func (x *Int64) Load() int64                      { return x.v }
func (x *Int64) Store(v int64)                    { x.v = v }
func (x *Int64) Add(d int64) int64                { return add(&x.v, d) }
func (x *Int64) Swap(v int64) int64               { return swap(&x.v, v) }
func (x *Int64) CompareAndSwap(old, v int64) bool { return cas(&x.v, old, v) }
func (x *Int64) And(m int64) int64                { return and(&x.v, m) }
func (x *Int64) Or(m int64) int64                 { return or(&x.v, m) }

func LoadUint32(p *uint32) uint32                        { return *p }
func StoreUint32(p *uint32, v uint32)                    { *p = v }
func AddUint32(p *uint32, d uint32) uint32               { return add(p, d) }
func SwapUint32(p *uint32, v uint32) uint32              { return swap(p, v) }
func CompareAndSwapUint32(p *uint32, old, v uint32) bool { return cas(p, old, v) }
func AndUint32(p *uint32, m uint32) uint32               { return and(p, m) }
func OrUint32(p *uint32, m uint32) uint32                { return or(p, m) }

type Uint32 struct{ v uint32 }

func (x *Uint32) Load() uint32                      { return x.v }
func (x *Uint32) Store(v uint32)                    { x.v = v }
func (x *Uint32) Add(d uint32) uint32               { return add(&x.v, d) }
func (x *Uint32) Swap(v uint32) uint32              { return swap(&x.v, v) }
func (x *Uint32) CompareAndSwap(old, v uint32) bool { return cas(&x.v, old, v) }
func (x *Uint32) And(m uint32) uint32               { return and(&x.v, m) }
func (x *Uint32) Or(m uint32) uint32                { return or(&x.v, m) }

func LoadUint64(p *uint64) uint64                        { return *p }
func StoreUint64(p *uint64, v uint64)                    { *p = v }
func AddUint64(p *uint64, d uint64) uint64               { return add(p, d) }
func SwapUint64(p *uint64, v uint64) uint64              { return swap(p, v) }
func CompareAndSwapUint64(p *uint64, old, v uint64) bool { return cas(p, old, v) }
func AndUint64(p *uint64, m uint64) uint64               { return and(p, m) }
func OrUint64(p *uint64, m uint64) uint64                { return or(p, m) }

type Uint64 struct{ v uint64 }

func (x *Uint64) Load() uint64                      { return x.v }
func (x *Uint64) Store(v uint64)                    { x.v = v }
func (x *Uint64) Add(d uint64) uint64               { return add(&x.v, d) }
func (x *Uint64) Swap(v uint64) uint64              { return swap(&x.v, v) }
func (x *Uint64) CompareAndSwap(old, v uint64) bool { return cas(&x.v, old, v) }
func (x *Uint64) And(m uint64) uint64               { return and(&x.v, m) }
func (x *Uint64) Or(m uint64) uint64                { return or(&x.v, m) }

func LoadUintptr(p *uintptr) uintptr                        { return *p }
func StoreUintptr(p *uintptr, v uintptr)                    { *p = v }
func AddUintptr(p *uintptr, d uintptr) uintptr              { return add(p, d) }
func SwapUintptr(p *uintptr, v uintptr) uintptr             { return swap(p, v) }
func CompareAndSwapUintptr(p *uintptr, old, v uintptr) bool { return cas(p, old, v) }
func AndUintptr(p *uintptr, m uintptr) uintptr              { return and(p, m) }
func OrUintptr(p *uintptr, m uintptr) uintptr               { return or(p, m) }

type Uintptr struct{ v uintptr }

func (x *Uintptr) Load() uintptr                      { return x.v }
func (x *Uintptr) Store(v uintptr)                    { x.v = v }
func (x *Uintptr) Add(d uintptr) uintptr              { return add(&x.v, d) }
func (x *Uintptr) Swap(v uintptr) uintptr             { return swap(&x.v, v) }
func (x *Uintptr) CompareAndSwap(old, v uintptr) bool { return cas(&x.v, old, v) }
func (x *Uintptr) And(m uintptr) uintptr              { return and(&x.v, m) }
func (x *Uintptr) Or(m uintptr) uintptr               { return or(&x.v, m) }

type Bool struct{ v bool }

func (x *Bool) Load() bool                      { return x.v }
func (x *Bool) Store(v bool)                    { x.v = v }
func (x *Bool) Swap(v bool) bool                { return swap(&x.v, v) }
func (x *Bool) CompareAndSwap(old, v bool) bool { return cas(&x.v, old, v) }

type Pointer[T any] struct{ v *T }

func (x *Pointer[T]) Load() *T                      { return x.v }
func (x *Pointer[T]) Store(v *T)                    { x.v = v }
func (x *Pointer[T]) Swap(v *T) *T                  { return swap(&x.v, v) }
func (x *Pointer[T]) CompareAndSwap(old, v *T) bool { return cas(&x.v, old, v) }

func LoadPointer(p *unsafe.Pointer) unsafe.Pointer                        { return *p }
func StorePointer(p *unsafe.Pointer, v unsafe.Pointer)                    { *p = v }
func SwapPointer(p *unsafe.Pointer, v unsafe.Pointer) unsafe.Pointer      { return swap(p, v) }
func CompareAndSwapPointer(p *unsafe.Pointer, old, v unsafe.Pointer) bool { return cas(p, old, v) }

type Value struct{ v any }

func (x *Value) Load() any { return x.v }
func (x *Value) Store(v any) {
	if v == nil {
		panic("sync/atomic: store of nil value into Value")
	}
	x.v = v
}
func (x *Value) Swap(v any) any { old := x.v; x.Store(v); return old }
func (x *Value) CompareAndSwap(old, v any) bool {
	if x.v != old {
		return false
	}
	x.Store(v)
	return true
}
