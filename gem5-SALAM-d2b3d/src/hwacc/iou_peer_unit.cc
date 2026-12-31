#include "hwacc/iou_peer_unit.hh"

#include <cmath>

#include "base/trace.hh"
#include "debug/CommInterface.hh"

IouPeerUnit::IouPeerUnit(const IouPeerUnitParams &p)
    : ComputeUnit(p),
      // p.clock_period is ns; pre-scale to ps (1 tick) here so a non-
      // integer period (e.g. 2.3) isn't truncated -- clock_period is a
      // Param.Float for exactly this reason (see LLVMInterface's
      // clock_period for the same fix, applied earlier this session).
      clockPeriod((Tick)std::round(p.clock_period * 1000)),
      pipelineStages(p.pipeline_stages),
      boxesPerCycle(p.boxes_per_cycle),
      computeDoneEvent([this]{ computeDone(); }, name())
{}

void
IouPeerUnit::startup()
{
    // Register with the parent CommInterface so it calls initialize()
    // when DEV_INIT is written -- same as LLVMInterface::startup().
    comm->registerCompUnit(this);
}

void
IouPeerUnit::initialize()
{
    // hw/iou_top.c writes nk*nj (total comparisons for this pair) to the
    // CommInterface mmreg at byte offset 1 before writing DEV_INIT.
    uint32_t numComparisons = static_cast<uint32_t>(comm->getGlobalVar(0, 4));

    unsigned totalCycles = pipelineStages
        + (numComparisons + boxesPerCycle - 1) / boxesPerCycle;

    DPRINTF(CommInterface,
            "IouPeerUnit: num_comparisons=%u "
            "pipeline_stages=%u boxes_per_cycle=%u -> %u cycles\n",
            numComparisons, pipelineStages, boxesPerCycle, totalCycles);

    Tick delay = static_cast<Tick>(totalCycles) * clockPeriod;
    schedule(computeDoneEvent, curTick() + delay);
}
