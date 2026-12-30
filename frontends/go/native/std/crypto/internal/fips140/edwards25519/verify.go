package edwards25519

import "sync"

// Verification has two public bases. Go already prepares its generator.
// For a recurring verification point, prepare the same radix-16 layout
// with projective entries, avoiding an inversion per entry. Keep only one
// immutable table. Neither signatures nor secret material enter this cache.
type verificationTable [32]projLookupTable

var verification struct {
	mu    sync.Mutex
	last  *Point
	table *verificationTable
}

func repeatedBase(p *Point) *verificationTable {
	verification.mu.Lock()
	defer verification.mu.Unlock()
	if verification.last == nil || verification.last.Equal(p) != 1 {
		verification.last = new(Point).Set(p)
		verification.table = nil
		return nil
	}
	if verification.table == nil {
		table := new(verificationTable)
		var q Point
		q.Set(p)
		for i := range table {
			table[i].FromP3(&q)
			if i+1 < len(table) {
				for range 8 {
					q.Add(&q, &q)
				}
			}
		}
		verification.table = table
	}
	return verification.table
}

// VarTimeDoubleScalarBaseMult is used only with public verification inputs.
// Retain Go's single-use algorithm for new points. With both tables, each
// entry i already includes the factor 256^i. Accumulate the odd digits,
// multiply by 16, then accumulate the even digits, as in ScalarBaseMult.
func (v *Point) VarTimeDoubleScalarBaseMult(a *Scalar, A *Point, b *Scalar) *Point {
	checkInitialized(A)
	table := repeatedBase(A)
	if table == nil {
		return v.singleUseDoubleScalarBaseMult(a, A, b)
	}
	base := basepointTable()
	left, right := a.signedRadix16(), b.signedRadix16()
	var sum projP1xP1
	v.Set(NewIdentityPoint())
	for parity := 1; parity >= 0; parity-- {
		if parity == 0 {
			for range 4 {
				v.Add(v, v)
			}
		}
		for i := parity; i < 64; i += 2 {
			if d := left[i]; d != 0 {
				if d > 0 {
					sum.Add(v, &table[i/2].points[d-1])
				} else {
					sum.Sub(v, &table[i/2].points[-d-1])
				}
				v.fromP1xP1(&sum)
			}
			if d := right[i]; d != 0 {
				if d > 0 {
					sum.AddAffine(v, &base[i/2].points[d-1])
				} else {
					sum.SubAffine(v, &base[i/2].points[-d-1])
				}
				v.fromP1xP1(&sum)
			}
		}
	}
	return v
}
