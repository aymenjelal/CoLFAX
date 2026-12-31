#ifndef __HWACC_FIXED_LATENCY_UNIT_HH__
#define __HWACC_FIXED_LATENCY_UNIT_HH__

#include "hwacc/compute_unit.hh"
#include "params/FixedLatencyUnit.hh"
#include "sim/eventq.hh"

// Drop-in replacement for LLVMInterface.
//
// When the CommInterface triggers initialize(), reads the packed config
// written by top.ll at mmreg offset 1:
//   packed_config = (chunk_start << 9) | (num_boxes << 1) | which
// Extracts num_boxes and schedules the compute done event after:
//   pipeline_stages + num_boxes  cycles
// then calls comm->finish() (sets DEV_INTR, sends GIC interrupt).

class FixedLatencyUnit : public ComputeUnit
{
  private:
    int      clockPeriod;
    unsigned pipelineStages;  // latency floor independent of box count

    EventFunctionWrapper computeDoneEvent;
    void computeDone() { comm->finish(); }

  public:
    PARAMS(FixedLatencyUnit);
    FixedLatencyUnit(const FixedLatencyUnitParams &p);

    void startup() override;
    void initialize() override;
};

#endif // __HWACC_FIXED_LATENCY_UNIT_HH__
