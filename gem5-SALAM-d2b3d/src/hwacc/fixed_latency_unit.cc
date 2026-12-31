#include "hwacc/fixed_latency_unit.hh"

#include "base/trace.hh"
#include "debug/CommInterface.hh"

FixedLatencyUnit::FixedLatencyUnit(const FixedLatencyUnitParams &p)
    : ComputeUnit(p),
      clockPeriod(p.clock_period),
      pipelineStages(p.pipeline_stages),
      computeDoneEvent([this]{ computeDone(); }, name())
{}

void
FixedLatencyUnit::startup()
{
    // Register with the parent CommInterface so it calls initialize()
    // when DEV_INIT is written -- same as LLVMInterface::startup().
    comm->registerCompUnit(this);
}

void
FixedLatencyUnit::initialize()
{
    // top.ll writes packed_config = (chunk_start<<13) | (num_boxes<<1) | which
    // to the CommInterface mmreg at byte offset 1 before writing DEV_INIT.
    uint32_t packed = static_cast<uint32_t>(comm->getGlobalVar(0, 4));
    unsigned numBoxes = (packed >> 1) & 0xfff;

    unsigned totalCycles = pipelineStages + numBoxes;

    DPRINTF(CommInterface,
            "FixedLatencyUnit: packed_config=0x%08x num_boxes=%u "
            "pipeline_stages=%u -> %u cycles\n",
            packed, numBoxes, pipelineStages, totalCycles);

    Tick delay = static_cast<Tick>(totalCycles) * clockPeriod * 1000ULL;
    schedule(computeDoneEvent, curTick() + delay);
}
