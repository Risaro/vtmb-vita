/* CPU46 only. Same ARM ABI as out_70_ptr.ptrr1 (cpu, guest pc, this).
 * The two audited thunks leave guest ECX = this, EAX = result, and the
 * trampoline word below the restored ESP. No intermediate callbacks.
 * All other targets must enter the helper with its original arguments. */
.syntax unified
.arm
.section .text.iterator, "ax", %progbits
.macro getter name, target, offset
.global \name
.type \name, %function
\name:
    movw ip, #:lower16:\target
    movt ip, #:upper16:\target
    cmp r1, ip
    bne out_70_ptr.ptrr1
    ldr r3, [r0, #16]
    str r2, [r0, #4]
    movw ip, #:lower16:nat_guest_return
    movt ip, #:upper16:nat_guest_return
    str ip, [r3, #-4]
    .if \offset
    movw r1, #\offset
    add r2, r2, r1
    .endif
    str r2, [r0]
    mov r0, r2
    bx lr
.size \name, .-\name
.endm
getter iterator_handle, loc_10006393, 0x448
getter iterator_entity, loc_10006D07, 0
.section .note.GNU-stack, "", %progbits
