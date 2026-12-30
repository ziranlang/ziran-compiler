package main

import (
	"crypto/ed25519"
	"crypto/sha256"
	"encoding/hex"
	"fmt"
)

// Exercise single-use, repeated and replaced public keys. Check the RFC 8032
// empty-message vector separately from the cross-compiler comparisons.
func main() {
	seed, err := hex.DecodeString("9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60")
	if err != nil {
		panic(err)
	}
	key := ed25519.NewKeyFromSeed(seed)
	pub := key.Public().(ed25519.PublicKey)
	sig := ed25519.Sign(key, nil)
	if hex.EncodeToString(sig) != "e5564300c360ac729086e2cc806e828a84877f1eb8e5d974d873e065224901555fb8821590a33bacc61e39701cf9b46bd25bf5f0595bbe24655141438e7a100b" {
		panic("vector")
	}
	for range 3 {
		if !ed25519.Verify(pub, nil, sig) {
			panic("empty message")
		}
	}
	digest := sha256.New()
	for _, i := range []byte{1, 2, 3, 1, 4, 5} {
		s := sha256.Sum256([]byte{i})
		k := ed25519.NewKeyFromSeed(s[:])
		p := k.Public().(ed25519.PublicKey)
		for j := 0; j < 12; j++ {
			m := make([]byte, 1+j*j*3)
			m[0] = byte(j)
			signature := ed25519.Sign(k, m)
			digest.Write(signature)
			if !ed25519.Verify(p, m, signature) {
				panic("valid signature rejected")
			}
			m[0]++
			if ed25519.Verify(p, m, signature) {
				panic("wrong message accepted")
			}
			m[0]--
			signature[j%32] ^= 1
			if ed25519.Verify(p, m, signature) {
				panic("wrong signature accepted")
			}
			signature[j%32] ^= 1
			if ed25519.Verify(p, m, signature[:63]) {
				panic("short signature accepted")
			}
		}
		copy(pub, p)
		if ed25519.Verify(pub, nil, sig) {
			panic("wrong public key accepted")
		}
	}
	fmt.Println(hex.EncodeToString(digest.Sum(nil)))
}
