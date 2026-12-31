#!/bin/bash
BENCH=""
BENCH_PATH=""
CONFIG_NAME=""
FLAGS=""
# FLAGS="SALAM_Debug,CommInterface,NoncoherentDma,LLVMParse"
BUILD=False
DEBUG=False
PRINT_TO_FILE=False
VALGRIND=False

while [[ $# -gt 0 ]]; do
  case $1 in
    --bench)
      BENCH="$2"
      shift # past argument
      shift # past value
      ;;
    --bench-path)
      BENCH_PATH="$2"
      shift # past argument
      shift # past value
      ;;
    --config-name)
      CONFIG_NAME="$2"
      shift # past argument
      shift # past value
      ;;
    -f|--flags)
      FLAGS="$2"
      shift # past argument
      shift # past value
      ;;
    -d|--debug)
      DEBUG=True
      shift # past argument
      ;;
    -b|--build)
      BUILD=True
      shift # past argument
      ;;
    -p|--print)
      PRINT_TO_FILE=True
      shift # past argument
      shift # past value
      ;;
    -v|--valgrind)
      VALGRIND=True
      shift # past argument
      shift # past value
      ;;
    -*)
      echo "Unknown option $1"
      exit 1
      ;;
    *)
      shift # past argument
      ;;
  esac
done

if [ "$BENCH" == "" ]; then
	echo "BENCH env var is not set, exiting"
	exit 1
fi

if [ "$M5_PATH" == "" ]; then
	echo "M5_PATH env var is not set, exiting"
	exit 1
fi

if [ "$CONFIG_NAME" == "" ]; then
	CONFIG_NAME="config.yml"
fi

if [ "$BENCH_PATH" == "" ]; then
	BENCH_PATH=$BENCH
fi

if [ ${DEBUG} == True ]; then
	BINARY="gdb --args ${M5_PATH}/build/ARM/gem5.debug"
elif [ ${VALGRIND} == True ]; then
	BINARY="valgrind --leak-check=yes --suppressions=util/valgrind-suppressions --suppressions=util/salam.supp --track-origins=yes --error-limit=no --leak-check=full --show-leak-kinds=definite,possible --show-reachable=no --log-file=$BENCH.log  ${M5_PATH}/build/ARM/gem5.debug" #--gen-suppressions=all
else
	BINARY="${M5_PATH}/build/ARM/gem5.opt"
fi

KERNEL=$M5_PATH/"$BENCH_PATH"/sw/main.elf

SYS_OPTS="--mem-size=4GB \
		  --mem-channels=16 --mem-type=LPDDR5_6400_1x16_BG_BL32 \
          --kernel=$KERNEL \
          --disk-image=$M5_PATH/benchmarks/common/fake.iso \
          --machine-type=VExpress_GEM5_V1 \
          --dtb-file=none --bare-metal \
          --cpu-type=DerivO3CPU"

CACHE_OPTS="--caches --l2cache"

# Jetson AGX Thor-calibrated CPU config -- calibration v4, 2026-08-18.
# See gem5_replay/gem5_calibration.md "CALIBRATION v4" for how every value was
# derived. Result: mask 1.049x, project 1.099x vs measured Thor CPU.
#
# CACHE GEOMETRY is from the Neoverse V3AE TRM 101595_07_en (Tables 6-1, 7-1,
# 8-1). LATENCIES were measured: l2_latency_probe run on the Thor AND under
# gem5, tuned until the round trips matched (L1 1.540 vs 1.556 ns, L2 4.619 vs
# 4.463 ns). NOTE these are gem5 ARRAY ACCESS parameters, not load-to-use --
# feeding a measured load-to-use value straight in is what made the previous
# config 49% too slow on L2. Do not "correct" them from a datasheet figure
# without re-running the probe.
# Override any value from the environment, e.g. CALIB_CPU_CLOCK=2.2GHz.
# --sys-clock drives system.clk_domain, which EVERY accelerator object sits on
# (top, delta_to_boxes3d, both DMAs, the buses, the scratchpads). gem5 defaults
# it to 1GHz, so before this line the accelerator ran at an inherited default
# rather than a chosen frequency. It scales the accelerator stage linearly and
# therefore scales the overlap result -- set it deliberately.
CALIB_OPTS="--sys-clock=${CALIB_SYS_CLOCK:-1GHz} \
            --cpu-clock=${CALIB_CPU_CLOCK:-2.6GHz} \
            --l1d_size=${CALIB_L1D:-64kB} --l1i_size=${CALIB_L1I:-64kB} \
            --l2_size=${CALIB_L2:-1MB} \
            --l1d_assoc=${CALIB_L1D_ASSOC:-4} --l1i_assoc=${CALIB_L1I_ASSOC:-4} \
            --l2_assoc=${CALIB_L2_ASSOC:-8} \
"
# Prefetcher flags use ${VAR+...} so an EMPTY value omits the flag entirely
# (no prefetcher), unset keeps the calibrated default below. With the old
# ${VAR:-default} form an empty value silently restored StridePrefetcher --
# the same trap already fixed in thr_sweep_gem5.sh.
CALIB_L1D_HWP=${CALIB_L1D_HWP-StridePrefetcher}
CALIB_L2_HWP=${CALIB_L2_HWP-StridePrefetcher}
CALIB_OPTS="$CALIB_OPTS \
            ${CALIB_L1D_HWP:+--l1d-hwp-type=$CALIB_L1D_HWP} \
            ${CALIB_L2_HWP:+--l2-hwp-type=$CALIB_L2_HWP}"

# The knobs below exist only in FS configs that have been patched with the
# calibration arguments (see gem5_calibration.md). gem5 EXITS on an unrecognised
# option, so probe the config first rather than breaking every run that uses an
# unpatched benchmark.
# Probe the TEMPLATE, not configs/SALAM/fs_$BENCH.py. That generated file is a
# build artifact: systembuilder.py (invoked further down, AFTER this point)
# recreates it from fs_template.py on every run. Checking the generated file
# reads the PREVIOUS run's copy, so a freshly patched template would be missed
# for exactly one run -- which is precisely what happened on 2026-08-19.
CALIB_CFG="$M5_PATH/tools/SALAM-Configurator/fs_template.py"
if grep -q -- '--l2-latency' "$CALIB_CFG" 2>/dev/null; then
    CALIB_OPTS="$CALIB_OPTS \
            --l2-latency=${CALIB_L2_LAT:-4} \
            --l1d-latency=${CALIB_L1D_LAT:-3} \
            --core-width=${CALIB_CORE_WIDTH:-10} \
            --l1d-repl-policy=${CALIB_L1D_REPL:-RRIP} \
            --l1d-pf-degree=${CALIB_L1D_PF:-8}"
else
    echo "WARNING: $CALIB_CFG has no calibration arguments."
    echo "         (this is the CONFIGURATOR TEMPLATE, not the generated config)"
    echo "         Running gem5 DEFAULTS (L2 latency 20, L1D 2, width 8) --"
    echo "         roughly 5x the calibrated L2 latency. Apply the FS config"
    echo "         patch from gem5_calibration.md before trusting timing."
fi

OUTDIR=BM_ARM_OUT/$BENCH_PATH/

DEBUG_FLAGS=""

if [ "${FLAGS}"  != "" ]; then
	DEBUG_FLAGS+="--debug-flags="
	DEBUG_FLAGS+=$FLAGS
fi

RUN_SCRIPT="$BINARY $DEBUG_FLAGS --outdir=$OUTDIR \
			$M5_PATH/configs/SALAM/fs_$BENCH.py $SYS_OPTS \
			--accpath=$M5_PATH/$BENCH_PATH \
			--accbench=$BENCH $CACHE_OPTS $CALIB_OPTS"

if (! "$M5_PATH"/tools/SALAM-Configurator/systembuilder.py --sys-name "$BENCH" --bench-path "$BENCH_PATH" --config-name $CONFIG_NAME) then
	echo "Configurator failed"
	exit 1
fi

if [ $BUILD ]; then
  echo "Building Bench"
  make all -C "$M5_PATH/$BENCH_PATH"
fi

if [ ${PRINT_TO_FILE} == True ]; then
	mkdir -p "$OUTDIR"
	$RUN_SCRIPT > "${OUTDIR}"/debug-trace.txt 2>&1
else
	$RUN_SCRIPT
fi

# Debug Flags List
#
# IOAcc
# ClassDetail
# CommInterface
# ComputeUnit
# LLVMInterface
# ComputeNode
# LLVMRegister
# LLVMOp
# LLVMParse
# LLVMGEP
# LLVMRuntime == ComputeNode + LLVMRegister + LLVMOp + LLVMParse
# NoncoherentDma - bfs, fft, gemm, md-knn, nw, spmv
