# Copyright (c) 2012-2013 ARM Limited
# All rights reserved.
#
# The license below extends only to copyright in the software and shall
# not be construed as granting a license to any other intellectual
# property including but not limited to intellectual property relating
# to a hardware implementation of the functionality of the software
# licensed hereunder.  You may use the software subject to the license
# terms below provided that you ensure that this notice is replicated
# unmodified and in its entirety in all distributions of the software,
# modified or unmodified, in source code or in binary form.
#
# Copyright (c) 2006-2008 The Regents of The University of Michigan
# All rights reserved.
#
# Redistribution and use in source and binary forms, with or without
# modification, are permitted provided that the following conditions are
# met: redistributions of source code must retain the above copyright
# notice, this list of conditions and the following disclaimer;
# redistributions in binary form must reproduce the above copyright
# notice, this list of conditions and the following disclaimer in the
# documentation and/or other materials provided with the distribution;
# neither the name of the copyright holders nor the names of its
# contributors may be used to endorse or promote products derived from
# this software without specific prior written permission.
#
# THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
# "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
# LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
# A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
# OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
# SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
# LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
# DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
# THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
# (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
# OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

# Simple test script
#
# "m5 test.py"

import argparse
import sys
import os

import m5
from m5.defines import buildEnv
from m5.objects import *
from m5.params import NULL
from m5.util import addToPath, fatal, warn

addToPath('../')

from ruby import Ruby

from common import Options
from common import Simulation
from common import CacheConfig
from common import CpuConfig
from common import ObjectList
from common import MemConfig
from common.FileSystemConfig import config_filesystem
from common.Caches import *
from common.cpu2000 import *

def get_processes(args):
    """Interprets provided args and returns a list of processes"""

    multiprocesses = []
    inputs = []
    outputs = []
    errouts = []
    pargs = []

    workloads = args.cmd.split(';')
    if args.input != "":
        inputs = args.input.split(';')
    if args.output != "":
        outputs = args.output.split(';')
    if args.errout != "":
        errouts = args.errout.split(';')
    if args.options != "":
        pargs = args.options.split(';')

    idx = 0
    for wrkld in workloads:
        process = Process(pid = 100 + idx)
        process.executable = wrkld
        process.cwd = os.getcwd()

        if args.env:
            with open(args.env, 'r') as f:
                process.env = [line.rstrip() for line in f]

        if len(pargs) > idx:
            process.cmd = [wrkld] + pargs[idx].split()
        else:
            process.cmd = [wrkld]

        if len(inputs) > idx:
            process.input = inputs[idx]
        if len(outputs) > idx:
            process.output = outputs[idx]
        if len(errouts) > idx:
            process.errout = errouts[idx]

        multiprocesses.append(process)
        idx += 1

    if args.smt:
        assert(args.cpu_type == "DerivO3CPU")
        return multiprocesses, idx
    else:
        return multiprocesses, 1


parser = argparse.ArgumentParser()
Options.addCommonOptions(parser)
Options.addSEOptions(parser)

# --- calibration knobs (Jetson CPU model tuning) -------------------------
# These override generic gem5 defaults toward Thor's microarchitecture.
# --l2-latency: L2 tag/data/response latency in cycles (gem5 default 20;
#   Neoverse-V3AE L2 is faster, ~10-14). --l1d-pf-degree: StridePrefetcher
#   lookahead depth on L1D (default 4); higher = more timely prefetch.
parser.add_argument("--l2-latency", type=int, default=0,
                    help="override L2 tag/data/response latency (cycles); 0=leave default")
parser.add_argument("--l1d-pf-degree", type=int, default=0,
                    help="override L1D prefetcher degree; 0=leave default")
# --l1d-mshrs / --l2-mshrs: outstanding misses. mlp_probe.c measured ~10 (L1D)
#   and ~19 (L2) sustained on the Thor. L2's ~19 already matches gem5's default
#   of 20. L1D's 10 vs gem5's default 4 looked like a real correction but was
#   TESTED AND REJECTED: it made mask slower, because this loop is L1-miss/
#   L2-hit bound with ~0 L2 misses, so miss parallelism is not what limits it
#   (L2 *latency* is -- see --l2-latency). Both default to 0 = leave alone.
parser.add_argument("--l1d-mshrs", type=int, default=0,
                    help="override L1D MSHRs (outstanding misses); 0=leave default")
parser.add_argument("--l2-mshrs", type=int, default=0,
                    help="override L2 MSHRs (outstanding misses); 0=leave default")
# Core width / scheduler size. numIssuedDist shows gem5 pinned at its 8-wide
# issue cap for 53% of cycles on the mask loop while the Thor sustains a higher
# IPC, and rename.IQFullEvents fires on 5.8% of cycles -- so these two are the
# last unmeasured parameters. Widths are raised together because raising
# issueWidth alone just moves the cap to rename/dispatch. Set --core-width from
# issue_width_probe.c test 1 (clock-corrected), not by sweeping to fit.
parser.add_argument("--core-width", type=int, default=0,
                    help="set fetch/decode/rename/dispatch/issue/wb/commit width; 0=leave default (8)")
parser.add_argument("--num-iq-entries", type=int, default=0,
                    help="override instruction queue (scheduler) entries; 0=leave default (64)")
# --int-alu-count: number of integer ALU pipes. gem5's DefaultFUPool uses 6;
#   issue_width_probe.c test 1 measured 6.41 independent adds/cycle on the Thor
#   (counting only the 32 adds, excluding loop overhead), so the Thor has >=7
#   integer execution slots and gem5's 6 is a measured undercount.
parser.add_argument("--int-alu-count", type=int, default=0,
                    help="override integer ALU count in the FU pool; 0=leave default (6)")
# --fp-cmp-count: number of pipes that can execute FloatCmp (fcmp/fcmpe).
#   gem5 puts FloatCmp in FP_ALU alongside FloatAdd/FloatCvt with count=4, so it
#   models FOUR compares per cycle. The Neoverse V3 issues fcmpe on V0 only --
#   ONE per cycle (SWOG 110079_0000_3.0_en Table 3-11), and the Thor measures
#   exactly that: the masking scan bottoms out at 35,460 cycles for 35,204
#   elements (1.007 cyc/elem) and will not go faster however the loop is
#   written.
#
#   This is not a fitting knob. It is the difference that makes the Thor's scan
#   PORT-bound (one instruction per cycle on an 8-wide machine, leaving seven
#   idle issue slots) while gem5's is THROUGHPUT-bound (every slot busy). That
#   slack is where the Thor hides its per-survivor branch mispredict: measured
#   ~0 cyc/survivor with scan slack available, 14.5 without it. gem5, having no
#   slack, charges 20.1 either way.
#
#   CAVEAT: FloatCmpOp in the ARM decoder also covers fmin/fmax/fminnm/fmaxnm
#   (src/arch/arm/isa/insts/fp64.isa), which the V3 may issue on more pipes than
#   fcmpe. Constraining the class throttles those too. The masking scan contains
#   none of them; check before trusting this on other kernels.
parser.add_argument("--fp-cmp-count", type=int, default=0,
                    help="pipes able to execute FloatCmp (fcmp/fcmpe); "
                         "0=leave default (4, shared with FloatAdd/FloatCvt)")
# --squash-width: instructions gem5 removes per cycle when recovering from a
#   mispredicted branch. This is NOT a hardware width like the others -- it is
#   an artifact of how gem5 implements squashing. Real ARM cores restore the
#   rename map from a checkpoint in 1-2 cycles REGARDLESS of how many
#   instructions are in flight; gem5 instead walks the ROB at squashWidth per
#   cycle, so a deep speculative window costs proportionally more.
#
#   Measured here (variant F, no box read, K=14 vs K=182): 62 instructions
#   squashed and 23.0 cycles per mispredicted branch. At squashWidth=10 that is
#   ~6.2 cycles of pure walk. Raising this toward the ROB size approximates the
#   single-cycle checkpoint restore real hardware performs.
#
#   Note --core-width also sets squashWidth; this is applied afterwards so it
#   wins. Set it to numROBEntries (192) to model unlimited-rate squashing.
parser.add_argument("--squash-width", type=int, default=0,
                    help="instructions squashed per cycle on a mispredict; "
                         "0=follow --core-width (or gem5's default 8)")
# --l1d-repl-policy: L1 data cache replacement policy. gem5 defaults every cache
#   to LRURP. The V3AE TRM (101595_07_en) Table 7-1 states the L1 DATA cache uses
#   a Re-Reference Interval Prediction (RRIP) policy -- so LRU is a documented
#   mismatch, and correcting it is sourced rather than fitted.
#   For reference the same TRM gives Table 6-1 L1I = pseudo-LRU (gem5's LRURP is
#   a fair match) and Table 8-1 L2 = "dynamic biased", which has no gem5
#   equivalent and is left alone.
#   gem5's RRIPRP is BRRIPRP with btp=100, i.e. static RRIP (SRRIP).
#   EXPECTED EFFECT IS SMALL: the scan streams 141 kB through a 64 kB cache with
#   no reuse inside a pass, so nothing survives under ANY policy, and hardware
#   backend-L1D stalls measure only 0.62%. The reason to test it is the
#   unexplained fill-count gap -- gem5 does 7,163 demand MSHR misses/iteration
#   against the Thor's ~1,600 total line fills (94.5 demand + 1,507 HW prefetch),
#   i.e. 3.3x compulsory where the Thor is below it.
parser.add_argument("--l1d-repl-policy", type=str, default="",
                    choices=["", "RRIP", "BRRIP", "LRU"],
                    help="L1D replacement policy; ''=leave gem5 default (LRU). "
                         "V3AE TRM Table 7-1 documents RRIP.")
# --fetch-buffer-size: bytes of instruction memory gem5's fetch stage holds at
#   once (default 64 = one cache line). A loop spanning two buffers costs an
#   extra refill per iteration; the timed mask loop fits in one, but a larger
#   buffer may still reduce refills after the taken backedge. NOT a documented
#   V3AE quantity -- gem5's fetch buffer is a model construct with no direct
#   hardware counterpart. Fitting knob; label it as such if adopted.
# --l2-pf-degree: lines the L2 stride prefetcher runs ahead. gem5's
#   StridePrefetcher defaults to 4. The V3AE documents FAR more: IMP_CPUECTLR_EL1
#   [13:12] PF_SS_L2_DIST gives 22 / 40 / 60 lines ahead, defaulting to Dynamic,
#   and PF_MODE [14:11] sweeps four aggressiveness modes dynamically. So gem5 at
#   4 under-models the documented hardware by 5-15x. Same class of error as the
#   cache latencies: a gem5 default left in place that bears no relation to the
#   chip. 22 is the LEAST aggressive documented fixed setting -- the conservative
#   choice when the hardware default is adaptive and cannot be modelled directly.
#   CAVEAT: gem5's "degree" is prefetches issued per trigger access and ARM's
#   "distance" is lines ahead; they are the same idea but not provably the same
#   quantity, so this is documented-guided rather than exactly sourced.
parser.add_argument("--l2-pf-degree", type=int, default=0,
                    help="L2 stride prefetcher degree; 0=leave gem5 default (4). "
                         "V3AE PF_SS_L2_DIST documents 22/40/60 lines ahead.")
parser.add_argument("--fetch-buffer-size", type=int, default=0,
                    help="bytes in gem5's fetch buffer; 0=leave default (64)")
# --l1d-latency: L1 data cache tag/data/response latency in cycles (gem5
#   default 2). V3AE TRM/SWOG Table 3-7 gives load Exec Latency 4, and the
#   pointer-chase probe measured 4.05 cycles -- so gem5 is ALREADY OPTIMISTIC
#   here and the documented correction (2 -> 4) makes the ratio WORSE. Exposed
#   for completeness of the search; going BELOW 2 is pure fitting against a
#   measurement we took ourselves.
parser.add_argument("--l1d-latency", type=int, default=0,
                    help="L1D tag/data/response latency in cycles; 0=default (2)")

if '--ruby' in sys.argv:
    Ruby.define_options(parser)

args = parser.parse_args()

multiprocesses = []
numThreads = 1

if args.bench:
    apps = args.bench.split("-")
    if len(apps) != args.num_cpus:
        print("number of benchmarks not equal to set num_cpus!")
        sys.exit(1)

    for app in apps:
        try:
            if buildEnv['TARGET_ISA'] == 'arm':
                exec("workload = %s('arm_%s', 'linux', '%s')" % (
                        app, args.arm_iset, args.spec_input))
            else:
                exec("workload = %s(buildEnv['TARGET_ISA', 'linux', '%s')" % (
                        app, args.spec_input))
            multiprocesses.append(workload.makeProcess())
        except:
            print("Unable to find workload for %s: %s" %
                  (buildEnv['TARGET_ISA'], app),
                  file=sys.stderr)
            sys.exit(1)
elif args.cmd:
    multiprocesses, numThreads = get_processes(args)
else:
    print("No workload specified. Exiting!\n", file=sys.stderr)
    sys.exit(1)


(CPUClass, test_mem_mode, FutureClass) = Simulation.setCPUClass(args)
CPUClass.numThreads = numThreads

# Core width / IQ overrides must be applied to the CLASS, before the CPUs are
# instantiated below -- setting them on an existing cpu object is too late.
if args.core_width > 0:
    for w in ("fetchWidth", "decodeWidth", "renameWidth", "dispatchWidth",
              "issueWidth", "wbWidth", "commitWidth", "squashWidth"):
        if hasattr(CPUClass, w):
            setattr(CPUClass, w, args.core_width)
# Applied AFTER --core-width, which otherwise sets squashWidth along with every
# other width. See the argument's help text for why this one is not a width.
if args.squash_width > 0 and hasattr(CPUClass, "squashWidth"):
    CPUClass.squashWidth = args.squash_width
if args.fetch_buffer_size > 0 and hasattr(CPUClass, "fetchBufferSize"):
    CPUClass.fetchBufferSize = args.fetch_buffer_size
if args.num_iq_entries > 0 and hasattr(CPUClass, "numIQEntries"):
    CPUClass.numIQEntries = args.num_iq_entries
if args.int_alu_count > 0 or args.fp_cmp_count > 0:
    # DefaultFUPool hardcodes IntALU(count=6) and FP_ALU(count=4); rebuild the
    # same pool with only the requested counts changed, leaving every other unit
    # untouched.
    # NOTE: the pool must be attached to each INSTANTIATED cpu below, not to
    # CPUClass -- assigning a SimObject instance as a class attribute hangs
    # gem5 during config elaboration (no error, just never reaches instantiate).
    class _CalIntALU(IntALU):
        count = args.int_alu_count if args.int_alu_count > 0 else IntALU.count

    if args.fp_cmp_count > 0:
        # FloatCmp has to come OUT of FP_ALU to be limited on its own: leaving
        # it in and dropping FP_ALU's count would throttle FloatAdd and
        # FloatCvt with it. Split into two units -- a narrow compare pipe and
        # the original 4-wide unit for everything else. opLat stays at gem5's
        # 2; this constrains THROUGHPUT (issues per cycle), not latency, which
        # is the distinction the SWOG draws for V0.
        class _CalFPCmp(FUDesc):
            opList = [OpDesc(opClass='FloatCmp', opLat=2)]
            count = args.fp_cmp_count

        class _CalFPALU(FUDesc):
            opList = [OpDesc(opClass='FloatAdd', opLat=2),
                      OpDesc(opClass='FloatCvt', opLat=2)]
            count = 4
        _fp_units = [_CalFPCmp(), _CalFPALU()]
    else:
        _fp_units = [FP_ALU()]

    class _CalFUPool(FUPool):
        FUList = ([_CalIntALU(), IntMultDiv()] + _fp_units +
                  [FP_MultDiv(), ReadPort(), SIMD_Unit(), PredALU(),
                   WritePort(), RdWrPort(), IprPort()])

# Check -- do not allow SMT with multiple CPUs
if args.smt and args.num_cpus > 1:
    fatal("You cannot use SMT with multiple CPUs!")

np = args.num_cpus
mp0_path = multiprocesses[0].executable
system = System(cpu = [CPUClass(cpu_id=i) for i in range(np)],
                mem_mode = test_mem_mode,
                mem_ranges = [AddrRange(args.mem_size)],
                cache_line_size = args.cacheline_size)

if numThreads > 1:
    system.multi_thread = True

# Create a top-level voltage domain
system.voltage_domain = VoltageDomain(voltage = args.sys_voltage)

# Create a source clock for the system and set the clock period
system.clk_domain = SrcClockDomain(clock =  args.sys_clock,
                                   voltage_domain = system.voltage_domain)

# Create a CPU voltage domain
system.cpu_voltage_domain = VoltageDomain()

# Create a separate clock domain for the CPUs
system.cpu_clk_domain = SrcClockDomain(clock = args.cpu_clock,
                                       voltage_domain =
                                       system.cpu_voltage_domain)

# If elastic tracing is enabled, then configure the cpu and attach the elastic
# trace probe
if args.elastic_trace_en:
    CpuConfig.config_etrace(CPUClass, system.cpu, args)

# All cpus belong to a common cpu_clk_domain, therefore running at a common
# frequency.
for cpu in system.cpu:
    cpu.clk_domain = system.cpu_clk_domain

if ObjectList.is_kvm_cpu(CPUClass) or ObjectList.is_kvm_cpu(FutureClass):
    if buildEnv['TARGET_ISA'] == 'x86':
        system.kvm_vm = KvmVM()
        for process in multiprocesses:
            process.useArchPT = True
            process.kvmInSE = True
    else:
        fatal("KvmCPU can only be used in SE mode with x86")

# Sanity check
if args.simpoint_profile:
    if not ObjectList.is_noncaching_cpu(CPUClass):
        fatal("SimPoint/BPProbe should be done with an atomic cpu")
    if np > 1:
        fatal("SimPoint generation not supported with more than one CPUs")

for i in range(np):
    if args.smt:
        system.cpu[i].workload = multiprocesses
    elif len(multiprocesses) == 1:
        system.cpu[i].workload = multiprocesses[0]
    else:
        system.cpu[i].workload = multiprocesses[i]

    if args.int_alu_count > 0 or args.fp_cmp_count > 0:
        system.cpu[i].fuPool = _CalFUPool()   # own instance per CPU

    if args.simpoint_profile:
        system.cpu[i].addSimPointProbe(args.simpoint_interval)

    if args.checker:
        system.cpu[i].addCheckerCpu()

    if args.bp_type:
        bpClass = ObjectList.bp_list.get(args.bp_type)
        system.cpu[i].branchPred = bpClass()

    if args.indirect_bp_type:
        indirectBPClass = \
            ObjectList.indirect_bp_list.get(args.indirect_bp_type)
        system.cpu[i].branchPred.indirectBranchPred = indirectBPClass()

    system.cpu[i].createThreads()

if args.ruby:
    Ruby.create_system(args, False, system)
    assert(args.num_cpus == len(system.ruby._cpu_ports))

    system.ruby.clk_domain = SrcClockDomain(clock = args.ruby_clock,
                                        voltage_domain = system.voltage_domain)
    for i in range(np):
        ruby_port = system.ruby._cpu_ports[i]

        # Create the interrupt controller and connect its ports to Ruby
        # Note that the interrupt controller is always present but only
        # in x86 does it have message ports that need to be connected
        system.cpu[i].createInterruptController()

        # Connect the cpu's cache ports to Ruby
        ruby_port.connectCpuPorts(system.cpu[i])
else:
    MemClass = Simulation.setMemClass(args)
    system.membus = SystemXBar()
    system.system_port = system.membus.slave
    CacheConfig.config_cache(args, system)

    # --- apply calibration overrides (after caches exist) ----------------
    if args.l2_latency > 0 and hasattr(system, "l2"):
        system.l2.tag_latency = args.l2_latency
        system.l2.data_latency = args.l2_latency
        system.l2.response_latency = args.l2_latency
    if args.l2_mshrs > 0 and hasattr(system, "l2"):
        system.l2.mshrs = args.l2_mshrs
    if args.l2_pf_degree > 0 and hasattr(system, "l2") and \
            hasattr(system.l2, "prefetcher"):
        system.l2.prefetcher.degree = args.l2_pf_degree
    if args.l1d_pf_degree > 0:
        for cpu in system.cpu:
            if hasattr(cpu, "dcache") and hasattr(cpu.dcache, "prefetcher"):
                cpu.dcache.prefetcher.degree = args.l1d_pf_degree
    if args.l1d_mshrs > 0:
        for cpu in system.cpu:
            if hasattr(cpu, "dcache"):
                cpu.dcache.mshrs = args.l1d_mshrs
    if args.l1d_latency > 0:
        for cpu in system.cpu:
            if hasattr(cpu, "dcache"):
                cpu.dcache.tag_latency = args.l1d_latency
                cpu.dcache.data_latency = args.l1d_latency
                cpu.dcache.response_latency = args.l1d_latency
    if args.l1d_repl_policy:
        # Each cache needs its OWN policy instance -- sharing one SimObject
        # across caches is the same class of mistake as the fuPool trap.
        _rp = {"RRIP": RRIPRP, "BRRIP": BRRIPRP, "LRU": LRURP}[args.l1d_repl_policy]
        for cpu in system.cpu:
            if hasattr(cpu, "dcache"):
                cpu.dcache.replacement_policy = _rp()

    MemConfig.config_mem(args, system)
    config_filesystem(system, args)

system.workload = SEWorkload.init_compatible(mp0_path)

if args.wait_gdb:
    system.workload.wait_for_remote_gdb = True

root = Root(full_system = False, system = system)
Simulation.run(args, root, system, FutureClass)
