#pragma once
// A C function in the place of a standalone function of a translated module (tools/hook_entries.py does it in the linked ELF):
//   BL_HOOK(nat_client_10108A50);                         bl_old_nat_client_10108A50 is the function it replaces
//   void bl_new_nat_client_10108A50(_cpu *cpu, ...) { }   takes what the old one takes
// Not for nat_thunk_*: those end with a jump to the guest's return address, not with a return.
#if defined(BL_VITA) && defined(__arm__)
#define BL_HOOK(name) __asm__(".text\n.arm\n.align 2\n.globl bl_old_" #name "\n.type bl_old_" #name ", %function\nbl_old_" #name \
                              ":\n.word 0xe7f000f0, 0xe7f000f0, 0xe7f000f0, 0xe7f000f0, 0xe7f000f0, 0xe7f000f0\n")
#endif
