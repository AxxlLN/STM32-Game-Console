#include "early_registers.h"

.syntax unified
.cpu cortex-m7
.thumb

.section .isr_vector,"a",%progbits
.global bringup_vectors
bringup_vectors:
    .word _estack
    .word Reset_Handler
    /* NMI, faults and unexpected exceptions use a stackless diagnostic stop. */
    .word bringup_nmi_stop
    .rept 4
    .word bringup_fault_stop
    .endr
    .rept 4
    .word 0
    .endr
    .word bringup_fault_stop
    .word bringup_fault_stop
    .word 0
    .word bringup_fault_stop
    .word bringup_fault_stop
    .rept 150
    .word bringup_fault_stop
    .endr

.section .text.Reset_Handler,"ax",%progbits
.global Reset_Handler, bringup_early_supply_error, bringup_early_ready_timeout
.type Reset_Handler,%function
.thumb_func
Reset_Handler:
    /* Stay in Flash and avoid all stack accesses while leaving Run*. */
    cpsid i
    ldr r0, =EARLY_VTOR
    ldr r1, =bringup_vectors
    str r1, [r0]
    dsb sy
    isb sy

    ldr r1, =EARLY_PWR_CR3
    ldr r2, [r1]
    tst r2, #EARLY_SCUEN
    beq .Lcheck_supply
    bic r2, r2, #EARLY_SUPPLY_MASK
    orr r2, r2, #EARLY_LDOEN
    str r2, [r1]
    dsb sy
    ldr r2, [r1]
.Lcheck_supply:
    and r3, r2, #EARLY_SUPPLY_MASK
    cmp r3, #EARLY_LDOEN
    bne bringup_early_supply_error

    ldr r1, =EARLY_PWR_CSR1
    ldr r3, =4000000
.Lwait_active:
    ldr r0, [r1]
    tst r0, #EARLY_PWR_ACTVOSRDY
    bne .Lram_ready
    subs r3, #1
    bne .Lwait_active
bringup_early_ready_timeout:
    movs r3, #0xe2           /* r0 = observed CSR1, r2 = CR3 */
.Lstop_active:
    b .Lstop_active
bringup_early_supply_error:
    movs r3, #0xe1           /* r2 = observed CR3, configuration locked or rejected */
.Lstop_supply:
    b .Lstop_supply

.Lram_ready:
    /* ES0392 2.2.10 (Y/W): limit AXI SRAM read issuing capability to one. */
    ldr r0, =EARLY_DBGMCU_IDCODE
    ldr r1, [r0]
    lsrs r1, r1, #16
    movw r2, #EARLY_REV_Y_W
    cmp r1, r2
    bne .Linit_memory
    ldr r0, =EARLY_AXI_TARG7_FN_MOD
    ldr r1, [r0]
    orr r1, r1, #1
    str r1, [r0]
    dsb sy

.Linit_memory:
    ldr sp, =_estack
    ldr r0, =_sidata
    ldr r1, =_sdata
    ldr r2, =_edata
.Lcopy_data:
    cmp r1, r2
    bhs .Lzero_start
    ldrd r3, r4, [r0], #8
    strd r3, r4, [r1], #8
    b .Lcopy_data

.Lzero_start:
    ldr r1, =_sbss
    ldr r2, =_ebss
    movs r3, #0
    movs r4, #0
.Lzero_bss:
    cmp r1, r2
    bhs .Lstack_start
    strd r3, r4, [r1], #8
    b .Lzero_bss
.Lstack_start:
    /* Initialize the reserved stack with aligned AXI ECC words before C uses it. */
    ldr r1, =_stack_bottom
    ldr r2, =_estack
.Lzero_stack:
    strd r3, r4, [r1], #8
    cmp r1, r2
    blo .Lzero_stack
    dsb sy
#ifdef CONSOLE_RTOS
    /* Hard-float C may use CP10/CP11 before the scheduler starts. */
    ldr r0, =0xe000ed88
    ldr r1, [r0]
    orr r1, r1, #(0xf << 20)
    str r1, [r0]
    dsb sy
    isb sy
#endif
    bl bringup_main
    b bringup_fault_stop
.size Reset_Handler,.-Reset_Handler

.global bringup_nmi_stop
.type bringup_nmi_stop,%function
.thumb_func
bringup_nmi_stop:
    ldr r1, =EARLY_RCC_CIFR
    ldr r4, [r1]             /* Preserve original RCC flags for SWD. */
    tst r4, #EARLY_RCC_HSECSS
    beq bringup_fault_stop
    ldr r1, =EARLY_RCC_CICR
    movw r0, #EARLY_RCC_HSECSS
    str r0, [r1]
    dsb sy
    b bringup_fault_stop
.size bringup_nmi_stop,.-bringup_nmi_stop

.global bringup_fault_stop
.type bringup_fault_stop,%function
.thumb_func
bringup_fault_stop:
    mrs r0, ipsr
    ldr r1, =EARLY_CFSR
    ldr r2, [r1]             /* CFSR */
    ldr r3, [r1, #4]         /* HFSR */
.Lstop_exception:
    b .Lstop_exception
.size bringup_fault_stop,.-bringup_fault_stop
.section .note.GNU-stack,"",%progbits
