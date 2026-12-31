# Copyright (c) 2015, University of Kaiserslautern
# All rights reserved.
#
# Redistribution and use in source and binary forms, with or without
# modification, are permitted provided that the following conditions are
# met:
#
# 1. Redistributions of source code must retain the above copyright notice,
#    this list of conditions and the following disclaimer.
#
# 2. Redistributions in binary form must reproduce the above copyright
#    notice, this list of conditions and the following disclaimer in the
#    documentation and/or other materials provided with the distribution.
#
# 3. Neither the name of the copyright holder nor the names of its
#    contributors may be used to endorse or promote products derived from
#    this software without specific prior written permission.
#
# THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
# "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED
# TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
# PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER
# OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
# EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
# PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
# PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF
# LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING
# NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
# SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
#
# Authors: 	Matthias Jung
#			Frederik Lauer
include ../../../common/Makefile

CFLAGS      += $(MODE_FLAGS)
CXXFLAGS    += $(MODE_FLAGS)

OBJS         = boot.o ../../../common/syscalls.o data.o main.o isr.o frames.o iou_boxes.o wbf_boxes.o

main.elf: $(OBJS) $(LNK_SCRIPT) Makefile
	$(CC) $(LNK_FILE_OPT) -o $@ $(OBJS) $(LNK_OPT) -lm

boot.o: Makefile
	$(CPP) boot.s $(CFLAGS) | $(AS) $(ASFLAGS) -o boot.o

# Real frame data blob (regenerate with gen_frames.py)
frames.o: frames.S frames_input.bin Makefile
	$(CC) $(CFLAGS) -c frames.S -o frames.o

# Real IoU survivor-box blob (regenerate with gen_iou_boxes.py)
iou_boxes.o: iou_boxes.S iou_boxes.bin Makefile
	$(CC) $(CFLAGS) -c iou_boxes.S -o iou_boxes.o

# Real WBF input-box blob (regenerate with gen_wbf_boxes.py)
wbf_boxes.o: wbf_boxes.S wbf_boxes.bin Makefile
	$(CC) $(CFLAGS) -c wbf_boxes.S -o wbf_boxes.o

clean:
	rm -f *.o *.elf
