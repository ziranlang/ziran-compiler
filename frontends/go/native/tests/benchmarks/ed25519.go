// Measure signature creation and verification independently. Every verify
// consumes a valid signature created outside its timed region.
package main

import (
	"crypto/ed25519"
	"fmt"
	"os"
	"time"
)

func timed(name string, f func() int) {
	best := time.Hour
	var result int
	for range 5 {
		start := time.Now()
		result = f()
		best = min(best, time.Since(start))
	}
	fmt.Println(name, result)
	fmt.Fprintf(os.Stderr, "%-10s %8.3f ms\n", name, float64(best.Nanoseconds())/1e6)
}

func main() {
	const n = 64
	var public [n]ed25519.PublicKey
	var messages, same, rotating [n][]byte
	var signer ed25519.PrivateKey
	for i := range n {
		var seed [32]byte
		seed[0] = byte(i)
		key := ed25519.NewKeyFromSeed(seed[:])
		if i == 0 {
			signer = key
		}
		public[i] = key.Public().(ed25519.PublicKey)
		messages[i] = []byte{byte(i)}
		same[i] = ed25519.Sign(signer, messages[i])
		rotating[i] = ed25519.Sign(key, messages[i])
	}
	timed("sign", func() int {
		total := 0
		for i := range n {
			sig := ed25519.Sign(signer, messages[i])
			total += int(sig[0])
		}
		return total
	})
	timed("verify", func() int {
		count := 0
		for i := range n {
			if !ed25519.Verify(public[0], messages[i], same[i]) {
				panic("verification failed")
			}
			count++
		}
		return count
	})
	timed("rotate", func() int {
		count := 0
		for i := range n {
			if !ed25519.Verify(public[i], messages[i], rotating[i]) {
				panic("verification failed")
			}
			count++
		}
		return count
	})
}
