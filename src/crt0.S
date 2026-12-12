@ Cabecera mínima de módulo para nn::ro (formato NRO de Switch, 32 bits).
@ Los primeros 0x80 bytes de .text quedan libres para la cabecera NRO que escribe tools/elf2nro.py.
.syntax unified
.arch armv7-a
.arm

.section .text.crt0,"ax"
.global sa_latch_start
sa_latch_start:
    .word 0                              @ reservado
    .word sa_latch_mod0 - sa_latch_start @ desplazamiento a MOD0
    .space 0x78                          @ hueco para la cabecera NRO

.section .rodata.mod0,"a"
.global sa_latch_mod0
.hidden sa_latch_mod0
sa_latch_mod0:
    .ascii "MOD0"
    .word __dynamic_start__ - sa_latch_mod0
    .word __bss_start__ - sa_latch_mod0
    .word __bss_end__ - sa_latch_mod0
    .word 0                              @ eh_frame_hdr inicio (no usado)
    .word 0                              @ eh_frame_hdr fin (no usado)
    .word sa_latch_module_runtime - sa_latch_mod0

.section .bss,"aw",%nobits
.balign 4
.global sa_latch_module_runtime
.hidden sa_latch_module_runtime
sa_latch_module_runtime:
    .space 0xd0                          @ objeto de módulo que rellena el cargador

.text
.global sa_latch_init
.global sa_latch_fini
sa_latch_init:
sa_latch_fini:
    bx lr

.section .note.GNU-stack,"",%progbits
