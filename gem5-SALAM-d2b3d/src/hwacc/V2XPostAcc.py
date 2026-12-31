from m5.params import *
from m5.proxy import *
from m5.objects.Device import DmaDevice

class V2XPostAcc(DmaDevice):
    type       = 'V2XPostAcc'
    cxx_header = 'hwacc/v2x_post_acc.hh'

    # PIO register window (CPU-side, same address as old TOP CommInterface)
    pio_addr  = Param.Addr("PIO base address")
    pio_size  = Param.Addr(25, "PIO register file size in bytes")
    pio_delay = Param.Latency('1ns', "PIO access latency")

    gic     = Param.BaseGic(Parent.any, "GIC for interrupt delivery")
    int_num = Param.UInt32(68, "GIC interrupt number (same as old TOP CommInterface)")

    # Timing knobs
    clock_period       = Param.Int(1, "Accelerator clock period in ns (1 = 1 GHz)")
    num_compute_cycles = Param.Unsigned(
        100,
        "Compute latency in cycles. "
        "Set to (pipeline_depth + boxes_per_chunk / throughput) for your design."
    )

    # Workload geometry — must match defines.h / sw/main.cpp
    n_detections   = Param.Unsigned(64, "Number of detections per invocation")
    n_delta_fields  = Param.Unsigned(7,  "Input fields per detection (dx dy dz dd0 dd1 dd2 dyaw)")
    n_output_fields = Param.Unsigned(7,  "Output fields per detection (x y z d0 d1 d2 yaw)")
