#ifndef __HWACC_IOU_PEER_UNIT_HH__
#define __HWACC_IOU_PEER_UNIT_HH__

#include "hwacc/compute_unit.hh"
#include "params/IouPeerUnit.hh"
#include "sim/eventq.hh"

// Fixed-latency black box for iou_peer: fired once per (k,j) CAV pair,
// covering the whole nk*nj query-vs-comparison matrix for that pair in
// one shot, at a throughput of boxes_per_cycle comparisons/cycle once the
// pipeline is full. Deliberately a separate SimObject from
// FixedLatencyUnit (not a shared/generalized model) -- distinct hardware
// block, distinct formula.
//
// When the CommInterface triggers initialize(), reads the total
// comparison count (nk*nj) written at mmreg offset 1, and schedules the
// compute done event after:
//   pipeline_stages + ceil(nk*nj / boxes_per_cycle)  cycles
// then calls comm->finish() (sets DEV_INTR, sends GIC interrupt).

class IouPeerUnit : public ComputeUnit
{
  private:
    Tick     clockPeriod;      // pre-scaled to ps at construction
    unsigned pipelineStages;   // latency floor independent of box count
    unsigned boxesPerCycle;    // comparison throughput once pipeline is full

    EventFunctionWrapper computeDoneEvent;
    void computeDone() { comm->finish(); }

  public:
    PARAMS(IouPeerUnit);
    IouPeerUnit(const IouPeerUnitParams &p);

    void startup() override;
    void initialize() override;
};

#endif // __HWACC_IOU_PEER_UNIT_HH__
