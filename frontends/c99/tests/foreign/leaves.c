/* Functions that leave something in the parts of registers that the System V ABI for
 * x86-64 leaves open. GCC or Clang builds this, tools/test_foreign_objects.py links it.
 */
#define FUNCTION(name, body)                                                           \
  __asm__(".text\n.globl " name "\n.type " name ", @function\n" name ":\n" body        \
          "\n.size " name ", . - " name "\n.section .note.GNU-stack,\"\",@progbits\n"  \
          ".text")

/* Each gives back its argument, with other bits above the ones that count. */
FUNCTION("dirty_int",
         "mov %edi, %edi\nmovabs $0x5a5a5a5a00000000, %rax\nor %rdi, %rax\nret");
FUNCTION("dirty_short",
         "movzwl %di, %edi\nmovabs $0x5a5a5a5a5a5a0000, %rax\nor %rdi, %rax\nret");
FUNCTION("dirty_byte",
         "movzbl %dil, %edi\nmovabs $0x5a5a5a5a5a5a5a00, %rax\nor %rdi, %rax\nret");
FUNCTION(
    "dirty_float",
    "movss dirty_quarter(%rip), %xmm1\nunpcklps %xmm1, %xmm0\n"
    "unpcklps %xmm1, %xmm0\nret\n.section .rodata\ndirty_quarter: .float 0.25\n.text");

/* Calls the function in rdi with -2 as int, unsigned, signed char, unsigned char, short
 * and unsigned short, and the same six again on the stack. The callers that GCC and
 * Clang make extend the small ones to 32 bits, and nobody promises more. */
FUNCTION("dirty_call", "push %rbx\nmov %rdi, %rbx\n"
                       "movabs $0x5a5a5a5a0000fffe, %rax\npush %rax\n"
                       "movabs $0x5a5a5a5afffffffe, %rax\npush %rax\n"
                       "movabs $0x5a5a5a5a000000fe, %rcx\npush %rcx\n"
                       "push %rax\npush %rax\npush %rax\n"
                       "mov %rax, %rdi\nmov %rax, %rsi\nmov %rax, %rdx\n"
                       "mov %rax, %r8\nmovabs $0x5a5a5a5a0000fffe, %r9\n"
                       "call *%rbx\nadd $48, %rsp\npop %rbx\nret");

/* Calls the variadic function in rdi with 9 and nine int that are -2. */
FUNCTION("dirty_variadic",
         "push %rbx\nmov %rdi, %rbx\nmovabs $0x5a5a5a5afffffffe, %rax\n"
         "push %rax\npush %rax\npush %rax\npush %rax\n"
         "mov %rax, %rsi\nmov %rax, %rdx\nmov %rax, %rcx\nmov %rax, %r8\n"
         "mov %rax, %r9\nmovabs $0x5a5a5a5a00000009, %rdi\n"
         "movabs $0x5a5a5a5a5a5a5a00, %rax\ncall *%rbx\nadd $32, %rsp\n"
         "pop %rbx\nret");
