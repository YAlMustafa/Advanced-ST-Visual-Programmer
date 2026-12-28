@ Sector hash used by AST Programmer to find out which flash sectors already hold the right data and to
@ verify after programming, without reading the flash back over the debug link.
@ Runs on every Cortex-M (Armv6-M instructions only), position independent.
@   r0 = table of { addr, length (multiple of 4), sum, sumOfSums, rotXor }, r1 = number of entries
@ Rebuild: arm-none-eabi-as -mcpu=cortex-m0 hash_stub.s -o x.o && arm-none-eabi-objcopy -O binary x.o x.bin
    .syntax unified
    .cpu cortex-m0
    .thumb
    push  {r4-r7, lr}
entry:
    cmp   r1, #0
    beq   done
    ldr   r2, [r0, #0]
    ldr   r3, [r0, #4]
    adds  r3, r2, r3
    mov   r12, r1
    movs  r1, #13
    movs  r4, #0
    movs  r5, #0
    movs  r6, #0
    b     check
word:
    ldmia r2!, {r7}
    adds  r4, r4, r7
    adds  r5, r5, r4
    eors  r6, r7
    rors  r6, r1
check:
    cmp   r2, r3
    bne   word
    str   r4, [r0, #8]
    str   r5, [r0, #12]
    str   r6, [r0, #16]
    adds  r0, #20
    mov   r1, r12
    subs  r1, #1
    b     entry
done:
    movs  r0, #1
    pop   {r4-r7, pc}
