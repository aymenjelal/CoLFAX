#include "bench.h"

/*
 * Interrupt context: no printf/stdio here -- newlib is not reentrant, and
 * any work in this window inflates the measured accelerator-to-CPU latency.
 */
#define TOP_IRQ_ID       68
#define IOU_TOP_IRQ_ID   70
#define IOU_STAGE_IRQ_ID 71
#define WBF_TOP_IRQ_ID   72
#define WBF_STAGE_IRQ_ID 73
#define NMS_STAGE_IRQ_ID 74
#define DMA_OUT_IRQ_ID   96

extern volatile uint8_t * top;
extern volatile uint8_t * iou_top;
extern volatile uint8_t * iou_stage;
extern volatile uint8_t * wbf_top;
extern volatile uint8_t * wbf_stage;
extern volatile uint8_t * nms_stage;

/* Set (not counted) on every dma_out completion. Interrupts may coalesce,
 * so this is only a "something drained -- go read DMA_OUT_DoneCount" nudge;
 * the exact chunk count comes from the monotonic hardware counter. */
volatile int chunk_ready;

/* Bumped once per iou_top fire (one (k,j) CAV-pair invocation), mirroring
 * `stage`'s role for `top`. iou_peer (IouPeerUnit) itself has no CPU
 * interrupt anymore -- it's driven/polled by iou_top's hardware, the same
 * way delta_to_boxes3d is driven by top, not fired by the CPU directly. */
volatile int iou_top_stage;

/* Bumped once when iou_stage's single per-frame fire completes. */
volatile int iou_stage_done;

/* Bumped once per wbf_top fire (one label group). */
volatile int wbf_top_stage;

/* Bumped once when wbf_stage's single per-frame fire completes. */
volatile int wbf_stage_done;

/* Bumped once when nms_stage's single per-frame fire completes. */
volatile int nms_stage_done;

void isr(unsigned irq_id)
{
	if (irq_id == DMA_OUT_IRQ_ID) {
		/* Wake-up flag only. DmaOutFlags is top's own completion
		 * handshake; the CPU must never write it. */
		chunk_ready = 1;
	} else if (irq_id == IOU_TOP_IRQ_ID) {
		iou_top_stage += 1;
		*iou_top = 0x00;
	} else if (irq_id == IOU_STAGE_IRQ_ID) {
		iou_stage_done += 1;
		*iou_stage = 0x00;
	} else if (irq_id == WBF_TOP_IRQ_ID) {
		wbf_top_stage += 1;
		*wbf_top = 0x00;
	} else if (irq_id == WBF_STAGE_IRQ_ID) {
		wbf_stage_done += 1;
		*wbf_stage = 0x00;
	} else if (irq_id == NMS_STAGE_IRQ_ID) {
		nms_stage_done += 1;
		*nms_stage = 0x00;
	} else {
		/* TOP_IRQ_ID: top finished a full CAV invocation. */
		stage += 1;
		*top = 0x00;
	}
}
