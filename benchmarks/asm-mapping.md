# Sparse guest memory on Linux

These measurements cover execution of a saved compact ZX image, including
process startup and exit. They do not measure compilation. The test reserves
private anonymous data, writes one byte at each end and checks the last byte.
Run the writer from `tests/asm_ir_image.py` with arguments `1 image.zx 6`
and the following standard input. Substitute each size in bytes for `N`.

```asm
global main
main: mov rsi,N
mov edx,3
mov r10d,34
xor r9d,r9d
mov eax,9
syscall
mov byte [rax],42
add rax,rsi
mov byte [rax-1],43
movzx edi,byte [rax-1]
sub edi,43
mov eax,60
syscall
```

Check the saved file with `spec/zx-spec/build/zx01-check`. Launch
`build/ziran-run image.zx` six times from a small C process using fork,
execv and wait4. Use CLOCK_MONOTONIC from before fork through wait4 and
record ru_maxrss. A Python parent can obscure the peak of small processes.
All launches returned zero. Medians exclude the first launch per size.

| Bytes reserved | Compiler | Elapsed ms | Peak KiB | Image bytes |
| ---: | --- | ---: | ---: | ---: |
| 4096 | 990a88d2 | 0.568 | 3212 | 3420 |
| 4096 | 7812de7e | 0.504 | 3172 | 3680 |
| 268435456 | 990a88d2 | 1.244 | 3848 | 3424 |
| 268435456 | 7812de7e | 0.791 | 3224 | 3684 |
| 4294967296 | 990a88d2 | 9.880 | 15876 | 3420 |
| 4294967296 | 7812de7e | 1.132 | 5328 | 3680 |

At 4 GiB the five measured times were 10.637, 11.868, 9.880, 8.698 and
9.637 ms before and 1.132, 1.104, 1.063, 1.587 and 1.157 ms after.
The change groups up to 1024 permissions into one fill and delays each
backing table until a write. It adds 260 bytes of helper code in this
fixture. Short runs include substantial process startup noise.
