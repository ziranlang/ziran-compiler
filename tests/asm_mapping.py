"""Private guest page reservations in saved assembly images."""


def check_mapping(probe, exit_result):
    def reserve(length, prot=3, flags=34, offset=0):
        return (f'mov rsi,{length}\nmov edx,{prot}\nmov r10d,{flags}\n'
                f'mov r9,{offset}\nmov eax,9\nsyscall\n')

    for args, status in (((0,), 234), ((1, 4), 234), ((1, 3, 50), 234),
                         ((1, 3, 34, 1), 234), ((2**32 + 1,), 244), ((-1,), 244)):
        probe(reserve(*args) + exit_result, status)
    probe(reserve(1, 0) + 'shr rax,32' + exit_result, 1)
    probe(reserve(4097) + reserve(1) + 'shr rax,12' + exit_result, 2)
    # A larger request skips a one-page hole. The next small request reuses it.
    hole = reserve(12288) + 'lea rdi,[rax+4096]\nmov esi,1\nmov eax,11\nsyscall\n'
    probe(hole + reserve(8192) + 'shr rax,12' + exit_result, 3)
    probe(hole + reserve(8192) + reserve(1) + 'shr rax,12' + exit_result, 1)
    probe(reserve(4194305) + 'lea rdi,[rax+4190208]\nmov esi,8192\nmov eax,11\nsyscall\n'
          + reserve(8192) + 'shr rax,12' + exit_result, 255)
