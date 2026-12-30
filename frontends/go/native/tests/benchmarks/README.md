# JSON and Ed25519 in the typed Go frontend

On 2026-12-30 the three `library_speed.go` workloads took less time on native
ZX than on Go 1.27.4. These are steady-state measurements on Linux, pinned
to logical CPU 19 of a Ryzen 9 9950X. Other work was running on the machine.

| Work per iteration | Go (ms) | ZX `448323b` (ms) | ZX `610e046` (ms) |
|---|---:|---:|---:|
| Encode 1,000 plain records | 0.175 | 0.280 | 0.120 |
| Decode 1,000 plain records | 0.385 | 0.640 | 0.120 |
| Sign and verify 20 messages with one key | 0.800 | 1.025 | 0.710 |

The three binaries ran in all six possible orders, six times each. Each
cell is the median of 36 runs, each taking the best of five timed iterations.
The harness checked program output against Go every time. The JSON test
checks every decoded value outside the timed section. It uses compact JSON
in declaration order with ASCII strings and a fresh destination slice.

A separate Ed25519 comparison at `d617720` used the same CPU and 31 runs
with alternating execution order. The subsequent change in `610e046` only
adds bounds checks in generated JSON decoders.

| Work per iteration | Go (ms) | ZX (ms) |
|---|---:|---:|
| Sign 64 messages | 0.75 | 1.01 |
| Verify 64 messages with one key | 1.79 | 1.23 |
| Verify 64 messages with 64 different keys | 1.80 | 2.26 |

Reusing the public point table helps consecutive verifications with the same
key. The best iteration excludes the cost of preparing that table. Signing
and verification with rotating keys still take longer than Go.

To compare the current checkout with Go, run these commands from
`frontends/go/native` on a Linux host with CPU 19 available. Choose a different
CPU if needed. Both commands build the Go executable and the native ZX image.

```sh
taskset -c 19 python3 tests/benchmark.py --rounds 36
taskset -c 19 python3 tests/benchmark.py --ed25519 --rounds 31
```
