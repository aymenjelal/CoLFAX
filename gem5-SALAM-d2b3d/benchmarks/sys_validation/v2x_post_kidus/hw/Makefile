TARGET=delta.ll top.ll iou_stage.ll iou_top.ll wbf_stage.ll wbf_top.ll nms_stage.ll

%.ll : %.c
	clang -O1 -S -target armv7-pc-none-eabi -emit-llvm $(MODE_FLAGS) -o $@ $<
build : $(TARGET)

clean:
	rm -f *.ll
