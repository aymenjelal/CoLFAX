#ifndef __HWACC_V2X_POST_ACC_HH__
#define __HWACC_V2X_POST_ACC_HH__

#include <cstring>
#include <vector>

#include "dev/arm/base_gic.hh"
#include "dev/dma_device.hh"
#include "mem/packet.hh"
#include "mem/packet_access.hh"
#include "params/V2XPostAcc.hh"

// Fixed-latency placeholder accelerator for the V2X post-processing pipeline.
//
// Full pipeline per invocation (matches the flow that RTL will eventually implement):
//   CPU writes DEV_INIT to flags register
//     → DMA reads input deltas from DRAM
//     → schedule(computeDoneEvent, clockEdge(Cycles(numComputeCycles)))
//     → DMA writes output boxes to DRAM
//     → GIC interrupt to CPU
//
// PIO register layout (25 bytes, base = pio_addr = 0x10020040):
//   [0]     flags   (uint8_t):  bit0=DEV_INIT  bit1=RUNNING  bit2=DEV_INTR
//   [1-8]   rd_addr (uint64_t): DRAM address of input delta tensor
//   [9-16]  unused  (uint64_t): (was anchors_addr; anchors are baked in here)
//   [17-24] wr_addr (uint64_t): DRAM address for output box tensor
//
// Software (main.cpp) writes rd_addr / wr_addr as 32-bit values (ARM is ILP32),
// then writes 0x01 to flags.  The ISR writes 0x00 to flags to clear DEV_INTR.

class V2XPostAcc : public DmaDevice
{
  private:
    Addr         pioAddr;
    Addr         pioSize;
    Tick         pioDelay;
    BaseGic     *gic;
    uint32_t     intNum;
    int          clockPeriod;       // accelerator clock period in nanoseconds
    unsigned     numComputeCycles;  // tunable: pipeline stages × boxes per invocation
    unsigned     nDetections;       // total boxes per invocation
    unsigned     nDeltaFields;      // input fields per box  (default 7)
    unsigned     nOutputFields;     // output fields per box (default 7)

    uint8_t mmreg[25];

    bool   running;
    Addr   deltasAddr;
    Addr   outputAddr;
    size_t inputBytes;
    size_t outputBytes;

    std::vector<uint8_t> inputBuf;   // DMA read target — timing only, data unused
    std::vector<uint8_t> outputBuf;  // DMA write source — zeros (no real compute yet)

    EventFunctionWrapper inputDmaDoneEvent;
    EventFunctionWrapper computeDoneEvent;
    EventFunctionWrapper outputDmaDoneEvent;

    void inputDmaDone();
    void computeDone();
    void outputDmaDone();

  public:
    PARAMS(V2XPostAcc);
    V2XPostAcc(const V2XPostAccParams &p);

    AddrRangeList getAddrRanges() const override;
    Tick read(PacketPtr pkt)  override;
    Tick write(PacketPtr pkt) override;
};

#endif // __HWACC_V2X_POST_ACC_HH__
