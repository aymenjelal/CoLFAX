from m5.params import *
from m5.proxy import *
from m5.objects.Device import DmaDevice

class NoncoherentDma(DmaDevice) :
    type = 'NoncoherentDma'
    cxx_header = 'hwacc/noncoherent_dma.hh'
    devicename = Param.String("noncoherent_dma", "Name of DMA device")
    cluster_dma = RequestPort("Cluster-side DMA port")
    pio_addr = Param.Addr("Device Address")
    pio_delay = Param.Latency('100ns', "PIO Latency")
    pio_size = Param.Addr(21, "MMR Size")
    buffer_size = Param.UInt64(1024, "Read buffer size")
    max_pending = Param.Unsigned(32, "Maximum number of pending DMA reads")
    max_req_size = Param.Unsigned(Parent.cache_line_size, "Maximum size of a DMA request")
    gic = Param.BaseGic(Parent.any, "Gic on which to trigger interrupts")
    int_num = Param.UInt32(200, "Interrupt number that connects to GIC")
    clock_period = Param.Int(10, "Clock period in ns")
    latch_interrupt = Param.Bool(False,
        "Keep the completion interrupt pending at the GIC until the CPU "
        "services it, like a latched interrupt-status register. When False "
        "(legacy), the interrupt is retracted as soon as the local flags "
        "register is acked -- which loses the interrupt if the flag owner "
        "acks before the CPU takes the IRQ.")
