/*
 * Copyright (c) 2015, University of Kaiserslautern
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are
 * met:
 *
 * 1. Redistributions of source code must retain the above copyright notice,
 *    this list of conditions and the following disclaimer.
 *
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * 3. Neither the name of the copyright holder nor the names of its
 *    contributors may be used to endorse or promote products derived from
 *    this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 * "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED
 * TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER
 * OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
 * EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
 * PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
 * PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF
 * LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING
 * NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
 * SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 *
 * Authors: Matthias Jung
 *          Frederik Lauer
 */

.section INTERRUPT_VECTOR, "x"
.global _Reset
_Reset:
    B Reset_Handler    /* Reset */
    B .                /* Undefined */
    B .                /* SWI */
    B .                /* Prefetch Abort */
    B .                /* Data Abort */
    B .                /* reserved */
    B irq_handler      /* IRQ */
    B .                /* FIQ */


.equ Len_Stack,        0x1000;  // 4kB of stack memory
.equ Len_IRQ_Stack,    0x1000;  // 4kB of stack memory for IRQ Mode
//.equ stack_base,      0x18000   // stack_base defined in Linker Script

//GIC_Distributor
//.equ GIC_Dist_Base,     0x1f001000
.equ GIC_Dist_Base,		0x2c001000

//Register offsets
.equ set_enable1,       0x104
.equ set_enable2,       0x108
.equ set_enable3,       0x10C   // interrupt IDs 96-127
// GICD_ICFGR6 (0xC00 + 6*4): config for IDs 96-111, 2 bits each.
// ID 96 => bits[1:0]; bit1=1 selects edge-triggered.
.equ int_config6,       0xC18

//Example definitions
//.equ timer_irq_id,      36   // 36 <64 => set_enable1 Reg
.equ timer_irq_id,    131   // 36 <64 => set_enable1 Reg
.equ kmio_irq_id,     44
.equ uart0_irq_id,    37
.equ rtc_irq_id,      36
.equ top_dev_id,      68
.equ iou_top_irq_id,  70   // iou_top fires this once per (k,j) pair
.equ iou_stage_irq_id,71   // iou_stage fires this once per frame
.equ wbf_top_irq_id,  72   // wbf_top fires this once per box/reset
.equ wbf_stage_irq_id,73   // wbf_stage fires this once per frame
.equ nms_stage_irq_id,74   // nms_stage fires this once per frame
.equ dma_out_irq_id,  96   // NoncoherentDma dma_out fires this per completed transfer

//GIC_CPU_INTERFACE
//.equ GIC_CPU_BASE,                  0x1f000100
.equ GIC_CPU_BASE,                  0x2c002000
.equ GIC_CPU_mask_reg_offset,       0x04
.equ GIC_CPU_Int_Ack_reg_offset,    0x0C
.equ GIC_CPU_End_of_int_offset,     0x10


.global Reset_Handler
Reset_Handler:
    // Set up stack pointers for IRQ processor mode
    mov R1, #0b11010010 // interrupts masked, MODE = IRQ   IRQ | FIQ | 0 | Mode[4:0]
    msr CPSR, R1    // change to IRQ mode
    ldr SP, =stack_base + Len_Stack + Len_IRQ_Stack // set IRQ stack

    // Change back to SVC (supervisor) mode with interrupts disabled
    mov R1, #0b11010011 // interrupts masked, MODE = SVC   IRQ | FIQ | 0 | Mode[4:0]
    msr CPSR, R1    // change to SVC mode
    ldr SP, =stack_base + Len_Stack // set stack

    // Enable MMU + caches so CPU accesses are cacheable and participate in
    // coherency with the (now l2coherent=True) accelerator DMA.
    bl setup_mmu

    // Enable individual interrupts, set target
    bl config_gic_dist

    // Enable individual interrupts, set target
    bl config_gic_cpu_interface

    // Enable interrupts in GIC Distributor
    ldr r0, =GIC_Dist_Base
    mov r1, #1
    str r1, [r0]

    // Enable IRQ interrupts in the processor:
    mov R1, #0b01010011 // IRQ not masked (=0), MODE = SVC   IRQ | FIQ | 0 | Mode[4:0]
    msr CPSR, R1

    bl main
    B .


// ---------------------------------------------------------------------------
// setup_mmu: identity-map 4GB with 1MB sections and enable MMU + caches.
//   0x00000000-0x000FFFFF : code/vectors  -> Normal cacheable (executable)
//   0x00100000-0x7FFFFFFF : all MMIO       -> Device (accel/GIC/peripherals)
//   0x80000000-0xFFFFFFFF : DRAM           -> Normal cacheable, Shareable
//   0xA1000000-0xA10FFFFF : .noncache       -> Normal Non-Cacheable (carved
//                                             out of the DRAM range above;
//                                             see boot.ld's .noncache section)
// Shareable Normal + the l2coherent DMA topology => CPU caches are snooped
// by the accelerator's writes (hardware coherency, no software maintenance).
// The .noncache exception exists because a DMA engine reading/writing an
// address the CPU's cache also holds a line for hits a gem5 snoop-filter
// bug ("SF value ... missing request bit" / "missing the original
// request") -- coherent_xbar.hh's DMA-connected bus falsely claims
// isSnooping()=true, so the filter tries to track it as a cache, and a
// real cache-to-DMA snoop response corrupts its bookkeeping. Non-cacheable
// means the CPU never holds a line there at all, so there's nothing to
// collide with. Currently holds only main.cpp's iou_real_box_count.
// ---------------------------------------------------------------------------
.equ PGTBL,       0x90000000      // 16KB-aligned page table base (free DRAM)
.equ ATTR_NORMAL, 0x11C0E         // section: Normal WBWA, Shareable, AP=RW, exec
.equ ATTR_DEVICE, 0x00C16         // section: Device, AP=RW, XN
// Accelerator MMIO (0x10000000): Normal Non-Cacheable so the CPU's UNALIGNED
// accesses to the packed TOP/DMA registers (TOP+1/+9/+17) don't alignment-
// fault as they would on Device memory. Uncacheable, so MMIO still works.
.equ ATTR_ACCEL,  0x01C12         // section: Normal Non-Cacheable, AP=RW, XN

.global setup_mmu
setup_mmu:
    push {r4-r6, lr}
    // ---- build the L1 translation table (4096 x 1MB section descriptors) ----
    ldr  r0, =PGTBL               // table base
    mov  r1, #0                   // section index i
    ldr  r2, =0xFFF               // last index (4095)
    ldr  r6, =0x800               // first DRAM section (0x80000000 >> 20)
mmu_fill:
    lsl  r3, r1, #20              // section base PA = i << 20
    cmp  r1, #0
    beq  mmu_normal               // i==0 -> code -> Normal
    ldr  r5, =0xA10
    cmp  r1, r5
    beq  mmu_accel                // i==0xA10 (0xA1000000) -> .noncache ->
                                   // Normal NC; must be checked before the
                                   // i>=0x800 DRAM catch-all below, since
                                   // 0xA10>0x800
    cmp  r1, r6
    bhs  mmu_normal               // i>=0x800 -> DRAM -> Normal
    ldr  r5, =0x100
    cmp  r1, r5
    beq  mmu_accel                // i==0x100 -> accelerator MMIO -> Normal NC
    ldr  r4, =ATTR_DEVICE         // else -> Device (GIC, UART, peripherals)
    b    mmu_store
mmu_accel:
    ldr  r4, =ATTR_ACCEL          // Normal NC (permits unaligned MMIO)
    b    mmu_store
mmu_normal:
    ldr  r4, =ATTR_NORMAL
mmu_store:
    orr  r3, r3, r4               // descriptor = base | attr
    str  r3, [r0, r1, lsl #2]     // table[i] = descriptor
    add  r1, r1, #1
    cmp  r1, r2
    bls  mmu_fill
    dsb

    // ---- program MMU registers ----
    ldr  r0, =PGTBL
    mcr  p15, 0, r0, c2, c0, 0    // TTBR0 = table base
    mov  r0, #0
    mcr  p15, 0, r0, c2, c0, 2    // TTBCR = 0 (TTBR0 covers all, short desc)
    ldr  r0, =0x55555555
    mcr  p15, 0, r0, c3, c0, 0    // DACR = all domains client

    // ---- invalidate TLB + branch predictor ----
    mov  r0, #0
    mcr  p15, 0, r0, c8, c7, 0    // TLBIALL
    mcr  p15, 0, r0, c7, c5, 6    // BPIALL
    dsb
    isb

    // ---- enable MMU (M), D-cache (C), I-cache (I) ----
    mrc  p15, 0, r0, c1, c0, 0    // read SCTLR
    orr  r0, r0, #0x1             // M  (MMU)
    orr  r0, r0, #0x4             // C  (D-cache)
    orr  r0, r0, #0x1000          // I  (I-cache)
    mcr  p15, 0, r0, c1, c0, 0    // write SCTLR
    dsb
    isb
    pop  {r4-r6, pc}


.global config_gic_dist
config_gic_dist:
    push {lr}
    /* Enable the Interrupt in the Set-Enable Register of the GIC Distributor
     *  Set-enable1 Reg Offset Address = 0x104
     *      Bits 0 to 31 correspond to interrupt input lines 32 to 63 respectively.
     *      A bit set to 1 indicates an enabled interrupt.
     *  Set-enable2 Reg Offset Address = 0x108
     *      Bits 0 to 31 correspond to interrupt input lines 64 to 95 respectively.
     *      A bit set to 1 indicates an enabled interrupt.
     *  This Example: Interrupt of timer0 => IRQ ID = 36
     */

    ldr r1, =GIC_Dist_Base + set_enable2    // r1 = Set-enable1 Reg Address
    // Enable top(68)=bit4, iou_top(70)=bit6, iou_stage(71)=bit7,
    // wbf_top(72)=bit8, wbf_stage(73)=bit9, nms_stage(74)=bit10 -- all
    // fall in the ID64-95 Set-Enable2 register (bit = ID-64).
    mov r2, #0x7D0

    ldr r3, [r1]    // read current register value
    orr r3, r3, r2  // set the enable bits
    str r3, [r1]    // store the new register value

    // Make ID 96 edge-triggered BEFORE enabling it. A DMA completion is a
    // one-shot event; as a (default) level interrupt its GIC pending bit is
    // cleared only by clearInt -- but top acks the DMA's own flag, not the
    // GIC, so the pending bit would never clear and the CPU would storm on
    // it forever. Edge-triggered lets the CPU's IAR-read clear pending.
    ldr r1, =GIC_Dist_Base + int_config6
    ldr r3, [r1]
    orr r3, r3, #0x2   // ID 96 = bits[1:0]; set bit1 => edge
    str r3, [r1]

    // Enable dma_out completion interrupt: ID 96 => set_enable3, bit 96-96=0
    ldr r1, =GIC_Dist_Base + set_enable3
    mov r2, #1
    ldr r3, [r1]
    orr r3, r3, r2
    str r3, [r1]

    /* Configure Interrupt Processor Taget
     * Reg offset  0x820     for ID32 − ID35
     *             0x824     for ID36 − ID39
     *             ...
     * default values are 0x01010101 => CPU0 is target for all.
     */
    pop {pc}


.global config_gic_cpu_interface
config_gic_cpu_interface:
    push {lr}

    // set Interrupt Priority mask (enable all priority levels)
    ldr r1, =GIC_CPU_BASE + GIC_CPU_mask_reg_offset
    ldr r2, =0xFFFF
    str r2, [r1]

    // set the enable bit in the GIC_CPU_INTERFACE
    mov r2, #1
    ldr r1, =GIC_CPU_BASE
    str r2, [r1]
    pop {pc}


// IRQ Handler that calls the ISR function in C
.global irq_handler
irq_handler:
    push {r0-r7,lr}

    // Read the interrupt acknowledge register of the GIC_CPU_INTERFACE
    ldr r1, =GIC_CPU_BASE + GIC_CPU_Int_Ack_reg_offset
    ldr r2, [r1]
    mov r4, r2   // keep the IRQ ID in a callee-saved reg across the C call

    // Dispatch to C for the interrupts we own (top=68, iou_top=70,
    // iou_stage=71, wbf_top=72, wbf_stage=73, nms_stage=74, dma_out=96)
    cmp   r2, #top_dev_id
    cmpne r2, #iou_top_irq_id
    cmpne r2, #iou_stage_irq_id
    cmpne r2, #wbf_top_irq_id
    cmpne r2, #wbf_stage_irq_id
    cmpne r2, #nms_stage_irq_id
    cmpne r2, #dma_out_irq_id
    bne   irq_end  // anything else: acknowledge and ignore

    mov r0, r2     // first C argument = IRQ ID
    BL isr

irq_end:
    // write the IRQ ID to the END_OF_INTERRUPT Register of GIC_CPU_INTERFACE
    mov r2, r4
    ldr r1, =GIC_CPU_BASE + GIC_CPU_End_of_int_offset
    str r2, [r1]

    pop {r0-r7,lr}
    subs pc, lr, #4
