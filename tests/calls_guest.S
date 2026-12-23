# SPDX-License-Identifier: MPL-2.0
# Guest code of tests/test_calls.c: assembled as x86-64 (tools/cpu/test_calls.sh), never linked;
# test_calls.c loads its bytes and finds the functions in the table at the start.
.intel_syntax noprefix
.text
.p2align 4
table:
    .quad state_probe - table, state_trap - table, state - table, sum12 - table, al_value - table
    .quad fp_mixed - table, clobber_all - table, call_pointer - table, trapping - table
    .quad trapping_site - table, caller - table, target - table, tail_caller - table
    .quad looper - table, looper_body - table, looper_flag - table, code_end - table

# Fills every register, the flags and the red zone, traps, then stores what it finds after.
.p2align 4
state_probe:
    push rbx
    push rbp
    push r12
    push r13
    push r14
    push r15
    .irp n, 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15
    vmovups ymm\n, [rip + state + 32 * \n]
    .endr
    push 0x8d5 - 0x40 + 2     # CF PF AF SF OF, not ZF
    popfq
    .irp n, 1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16
    mov qword ptr [rsp - 8 * \n], 0x1111000 + \n
    .endr
    movabs rax, 0xa000000000000001
    movabs rcx, 0xa000000000000002
    movabs rdx, 0xa000000000000003
    movabs rbx, 0xa000000000000004
    movabs rbp, 0xa000000000000005
    movabs rsi, 0xa000000000000006
    movabs rdi, 0xa000000000000007
    movabs r8, 0xa000000000000008
    movabs r9, 0xa000000000000009
    movabs r10, 0xa00000000000000a
    movabs r11, 0xa00000000000000b
    movabs r12, 0xa00000000000000c
    movabs r13, 0xa00000000000000d
    movabs r14, 0xa00000000000000e
    movabs r15, 0xa00000000000000f
state_trap:
    int3
    mov [rip + state + 512], rax
    mov [rip + state + 520], rcx
    mov [rip + state + 528], rdx
    mov [rip + state + 536], rbx
    mov [rip + state + 544], rbp
    mov [rip + state + 552], rsi
    mov [rip + state + 560], rdi
    mov [rip + state + 568], r8
    mov [rip + state + 576], r9
    mov [rip + state + 584], r10
    mov [rip + state + 592], r11
    mov [rip + state + 600], r12
    mov [rip + state + 608], r13
    mov [rip + state + 616], r14
    mov [rip + state + 624], r15
    .irp n, 1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16
    mov rax, [rsp - 8 * \n]
    mov [rip + state + 640 + 8 * \n], rax
    .endr
    pushfq
    pop rax
    mov [rip + state + 632], rax
    .irp n, 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15
    vmovups [rip + state + 800 + 32 * \n], ymm\n
    .endr
    pop r15
    pop r14
    pop r13
    pop r12
    pop rbp
    pop rbx
    mov eax, 77
    ret

# (a1 .. a12): sum of i * ai, and rbp's misalignment in the top byte (0 when right).
.p2align 4
sum12:
    push rbp
    mov rbp, rsp
    mov rax, rdi
    lea rax, [rax + rsi * 2]
    lea rdx, [rdx + rdx * 2]
    add rax, rdx
    lea rax, [rax + rcx * 4]
    lea r8, [r8 + r8 * 4]
    add rax, r8
    imul r9, r9, 6
    add rax, r9
    .irp n, 7,8,9,10,11,12
    imul rcx, [rbp + 16 + 8 * (\n - 7)], \n
    add rax, rcx
    .endr
    mov rcx, rbp
    and rcx, 15
    shl rcx, 56
    or rax, rcx
    pop rbp
    ret

.p2align 4
al_value:
    movzx eax, al
    ret

# (double, int, float, int, double): d0 + i0 * 10 + f1 * 100 + i1 * 1000 + d2 * 10000
.p2align 4
fp_mixed:
    cvtsi2sd xmm3, edi
    cvtss2sd xmm1, xmm1
    cvtsi2sd xmm4, esi
    mulsd xmm3, [rip + ten]
    mulsd xmm1, [rip + ten + 8]
    mulsd xmm4, [rip + ten + 16]
    mulsd xmm2, [rip + ten + 24]
    addsd xmm0, xmm3
    addsd xmm0, xmm1
    addsd xmm0, xmm4
    addsd xmm0, xmm2
    ret
.p2align 4
ten: .double 10.0, 100.0, 1000.0, 10000.0

# Leaves nothing as it was but rsp: the nested call has to give all of it back.
.p2align 4
clobber_all:
    .irp n, 1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16
    mov qword ptr [rsp - 8 * \n], -1
    .endr
    .irp n, 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15
    vpcmpeqd xmm\n, xmm\n, xmm\n
    .endr
    .irp r, rbx,rbp,r12,r13,r14,r15,r8,r9,r10,r11,rsi,rdi,rcx,rdx
    mov \r, -1
    .endr
    xor eax, eax
    mov eax, 5
    ret

# (fn, a): fn(a) + 1
.p2align 4
call_pointer:
    push rbx
    mov rax, rdi
    mov rdi, rsi
    call rax
    inc rax
    pop rbx
    ret

# (a): a * 2, with a trap at its entry.
.p2align 4
trapping:
trapping_site:
    int3
    lea rax, [rdi + rdi]
    ret

# (n): target() n times, summed: reached by a call (the thread's branch cache).
.p2align 4
caller:
    push rbx
    push r12
    mov rbx, rdi
    xor r12d, r12d
1:  call target
    add r12, rax
    dec rbx
    jnz 1b
    mov rax, r12
    pop r12
    pop rbx
    ret

.p2align 4
target:
    mov eax, 1
    add eax, 0
    nop
    nop
    nop
    ret

# Reaches target by a jump (a chained block exit).
.p2align 4
tail_caller:
    mov ecx, 3
    jmp target

# Spins in translated code, chained block to chained block, until looper_body becomes a ret.
.p2align 4
looper:
    xor eax, eax
looper_body:
    jmp 2f
    nop
    nop
    nop
2:  inc rax
    mov dword ptr [rip + looper_flag], 1
    jmp looper_body
    ret
.p2align 4
looper_flag: .quad 0

.p2align 5
state:
    .set value, 1
    .rept 128
    .long value
    .set value, value + 0x01010101
    .endr
    .fill 1024, 1, 0
code_end:
