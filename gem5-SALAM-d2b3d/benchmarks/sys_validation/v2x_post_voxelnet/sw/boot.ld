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
 			Frederik Lauer
 */


ENTRY(_Reset)
SECTIONS
{

	.text : {
		. = 0x00000000;
		boot.o (INTERRUPT_VECTOR)
		*(.text)
	}
	. = 0x80000000;

	.data : { *(.data) }
	.bss : { *(.bss COMMON) }
	. = ALIGN(8);
	stack_base = .;
	. = . + 0x1000; /* 4kB of stack memory*/
	. = . + 0x1000; /* 4kB of stack memory for IRQ*/
	PROVIDE (end = .)   ;

	/* Fixed, dedicated 1MB section mapped Normal Non-Cacheable in boot.s's
	 * page table (separate from the general 0x80000000+ DRAM range, which
	 * is Cacheable+Shareable). Anything placed here via
	 * __attribute__((section(".noncache"))) (see main.cpp's
	 * g_cav_boxes/g_cav_box_count) is never cached by the CPU, so DMA
	 * reads of CPU-written data never need a coherent snoop -- see
	 * iou_peer.h's file header for why that matters. */
	. = 0xA1000000;
	.noncache : { *(.noncache) }
}
