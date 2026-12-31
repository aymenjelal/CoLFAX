from m5.params import *
from m5.proxy import *
from m5.objects.ComputeUnit import ComputeUnit

class IouPeerUnit(ComputeUnit):
    type       = 'IouPeerUnit'
    cxx_header = 'hwacc/iou_peer_unit.hh'

    # Override parent's hw_int -- not needed for fixed-latency compute.
    hw_int = Param.HWInterface(NULL, "Unused -- no HW power/area model needed")

    clock_period    = Param.Float(1, "Clock period in ns (independent of CommInterface)")
    pipeline_stages = Param.Unsigned(17, "Pipeline fill latency in cycles")
    boxes_per_cycle = Param.Unsigned(8,
        "Comparison boxes processed per cycle once the pipeline is full. "
        "Total latency = pipeline_stages + ceil(num_boxes / boxes_per_cycle), "
        "where num_boxes is read from the packed config register."
    )
