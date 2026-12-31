#include "hwacc/v2x_post_acc.hh"

#include "base/trace.hh"
#include "debug/CommInterface.hh"

V2XPostAcc::V2XPostAcc(const V2XPostAccParams &p)
    : DmaDevice(p),
      pioAddr(p.pio_addr),
      pioSize(p.pio_size),
      pioDelay(p.pio_delay),
      gic(p.gic),
      intNum(p.int_num),
      clockPeriod(p.clock_period),
      numComputeCycles(p.num_compute_cycles),
      nDetections(p.n_detections),
      nDeltaFields(p.n_delta_fields),
      nOutputFields(p.n_output_fields),
      running(false),
      deltasAddr(0),
      outputAddr(0),
      inputBytes(nDetections * nDeltaFields * sizeof(uint32_t)),
      outputBytes(nDetections * nOutputFields * sizeof(uint32_t)),
      inputBuf(inputBytes, 0),
      outputBuf(outputBytes, 0),
      inputDmaDoneEvent([this]{ inputDmaDone(); }, name()),
      computeDoneEvent([this]{ computeDone(); }, name()),
      outputDmaDoneEvent([this]{ outputDmaDone(); }, name())
{
    memset(mmreg, 0, sizeof(mmreg));
}

AddrRangeList
V2XPostAcc::getAddrRanges() const
{
    AddrRangeList ranges;
    ranges.push_back(RangeSize(pioAddr, pioSize));
    return ranges;
}

Tick
V2XPostAcc::read(PacketPtr pkt)
{
    Addr offset = pkt->getAddr() - pioAddr;
    pkt->setData(mmreg + offset);
    pkt->makeAtomicResponse();
    return pioDelay;
}

Tick
V2XPostAcc::write(PacketPtr pkt)
{
    Addr offset = pkt->getAddr() - pioAddr;
    pkt->writeData(mmreg + offset);
    pkt->makeAtomicResponse();

    // Only act on a write to the flags byte that sets DEV_INIT while idle.
    if (offset == 0 && !running && (mmreg[0] & 0x01)) {
        mmreg[0] = 0x02;  // clear DEV_INIT, set RUNNING
        running   = true;

        // Extract 32-bit DRAM addresses written by the 32-bit ARM CPU.
        uint32_t d, o;
        memcpy(&d, mmreg + 1,  sizeof(uint32_t));
        memcpy(&o, mmreg + 17, sizeof(uint32_t));
        deltasAddr = static_cast<Addr>(d);
        outputAddr = static_cast<Addr>(o);

        DPRINTF(CommInterface,
                "V2XPostAcc: DEV_INIT — rd=0x%08x wr=0x%08x "
                "inputBytes=%zu outputBytes=%zu numComputeCycles=%u\n",
                deltasAddr, outputAddr, inputBytes, outputBytes, numComputeCycles);

        dmaRead(deltasAddr, inputBytes, &inputDmaDoneEvent, inputBuf.data());
    }
    return pioDelay;
}

void
V2XPostAcc::inputDmaDone()
{
    DPRINTF(CommInterface, "V2XPostAcc: input DMA done — scheduling %u compute cycles\n",
            numComputeCycles);

    // schedule(computeDoneEvent, clockEdge(Cycles(numComputeCycles)))
    // Using manual tick arithmetic to match SALAM's clock_period convention.
    Tick computeTicks = static_cast<Tick>(numComputeCycles) * clockPeriod * 1000ULL;
    schedule(computeDoneEvent, curTick() + computeTicks);
}

void
V2XPostAcc::computeDone()
{
    DPRINTF(CommInterface, "V2XPostAcc: compute done — starting output DMA\n");
    // outputBuf is zero-filled (no real compute yet); replace with real output
    // once RTL is wrapped here.
    dmaWrite(outputAddr, outputBytes, &outputDmaDoneEvent, outputBuf.data());
}

void
V2XPostAcc::outputDmaDone()
{
    DPRINTF(CommInterface, "V2XPostAcc: output DMA done — signalling CPU (int %u)\n",
            intNum);
    mmreg[0] = 0x04;  // set DEV_INTR
    running   = false;
    gic->sendInt(intNum);
}
