"""Compare complete destination bits and architecturally defined flags."""


def check_rotates(compare):
    rows = []
    for word in (0x80017fff018055aa, 0x7ffefefe8080ff01):
        for count in (0, 1, 2, 8, 9, 15, 16, 17, 31, 32, 33, 63, 64, 65, 255):
            rows.append(word.to_bytes(8, 'little') + bytes([count]) + bytes(55))
    for op in ('rol', 'ror', 'rcl', 'rcr'):
        for reg, mask in (('ah', 31), ('ax', 31), ('eax', 31), ('rax', 63)):
            # The helper writes the whole 64-byte buffer. Mask out OF and
            # dependent conditions when the masked count exceeds one.
            compare(f'''mov rax,[rsp]
movzx ecx,byte [rsp+8]
mov edx,1
cmp edx,2
{op} {reg},cl
mov [rsp],rax
setc [rsp+9]
seta [rsp+10]
setz [rsp+11]
sets [rsp+12]
setp [rsp+13]
seto [rsp+14]
setl [rsp+15]
setg [rsp+16]
and ecx,{mask}
cmp ecx,1
jbe .done
mov dword [rsp+14],0
.done:''', rows)
    compare('''push qword [rsp]
pause
pop qword [rsp+8]
clc
rcr qword [rsp+8],1
setnc [rsp+16]
seto [rsp+17]
rol byte [rsp],8
setc [rsp+18]
rcl byte [rsp+1],9
setc [rsp+19]''', rows[:1]+rows[-1:])
    print(16*len(rows)+2, 'native rotate and memory stack cases passed both layouts')
    import struct
    count = 0
    for width, dst, src, size in [(16, 'ax', 'dx', 'word'), (32, 'eax', 'edx', 'dword'),
                                  (64, 'rax', 'rdx', 'qword')]:
        rows = [struct.pack('<QQB', x, y, n) + bytes(47)
                for n in (0, 1, 2, width-1, width, 64, 65)
                for x, y in [(0, 1), (2**64-1, 0), (0xa0abf0dc0879559f, 0x218780007abcdeff)]]
        for op in ('shld', 'shrd'):
            compare(f'''mov rax,[rsp]
mov rdx,[rsp+8]
movzx ecx,byte [rsp+16]
cmp ecx,2
{op} {dst},{src},cl
mov [rsp+24],rax
setc [rsp+32]
setz [rsp+33]
sets [rsp+34]
setp [rsp+35]
{op} {size} [rsp],{src},1
seto [rsp+36]
setc [rsp+37]
{op} {src},{src},2
mov [rsp+40],rdx''', rows)
            count += len(rows)
    print(count, 'native double shifts passed both layouts')
