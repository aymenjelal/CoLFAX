from m5.params import *
from m5.proxy import *
from m5.objects.ComputeUnit import ComputeUnit

class FixedLatencyUnit(ComputeUnit):
    type       = 'FixedLatencyUnit'
    cxx_header = 'hwacc/fixed_latency_unit.hh'

    # Override parent's hw_int -- not needed for fixed-latency compute.
    hw_int = Param.HWInterface(NULL, "Unused -- no HW power/area model needed")

    clock_period    = Param.Int(1, "Clock period in ns (must match CommInterface)")
    pipeline_stages = Param.Unsigned(10,
        "Pipeline depth in cycles. "
        "Total latency = pipeline_stages + num_boxes, "
        "where num_boxes is read from the packed config register written by top.ll."
    )
