import argparse
import os
import numpy as np
import onnx
from onnx import helper, numpy_helper
import tensorrt as trt

TRT_LOGGER = trt.Logger(trt.Logger.INFO)


def fix_onnx_squeeze(onnx_path: str) -> str:
    """Fix dynamic Squeeze nodes by injecting a constant axes input."""
    m = onnx.load(onnx_path)
    fixed = False

    for node in m.graph.node:
        if node.op_type == "Squeeze" and len(node.input) == 1:
            print(f"Fixing Squeeze node: {node.input} -> {node.output}")
            axes_name = node.output[0] + "_squeeze_axes"
            axes_const = helper.make_node(
                "Constant",
                inputs=[],
                outputs=[axes_name],
                value=numpy_helper.from_array(np.array([1], dtype=np.int64), name=axes_name),
            )
            node.input.append(axes_name)
            idx = list(m.graph.node).index(node)
            m.graph.node.insert(idx, axes_const)
            fixed = True

    if not fixed:
        print("No Squeeze nodes needed fixing.")
        return onnx_path

    fixed_path = onnx_path.replace(".onnx", "_fixed.onnx")
    onnx.save(m, fixed_path)
    print(f"Saved fixed ONNX to: {fixed_path}")
    return fixed_path


def build_engine(onnx_path: str, engine_path: str,
                 min_n: int, opt_n: int, max_n: int):
    assert os.path.exists(onnx_path), f"Missing ONNX: {onnx_path}"

    # Auto-fix Squeeze nodes before parsing
    onnx_path = fix_onnx_squeeze(onnx_path)

    builder = trt.Builder(TRT_LOGGER)
    network = builder.create_network(
        1 << int(trt.NetworkDefinitionCreationFlag.EXPLICIT_BATCH)
    )
    parser = trt.OnnxParser(network, TRT_LOGGER)

    with open(onnx_path, "rb") as f:
        if not parser.parse(f.read()):
            print("ONNX parse failed. Errors:")
            for i in range(parser.num_errors):
                print(parser.get_error(i))
            raise SystemExit(1)

    config = builder.create_builder_config()
    config.set_memory_pool_limit(trt.MemoryPoolType.WORKSPACE, 2 << 30)

    profile = builder.create_optimization_profile()
    profile.set_shape("voxel_features",   min=(min_n, 32, 4), opt=(opt_n, 32, 4), max=(max_n, 32, 4))
    profile.set_shape("voxel_coords",     min=(min_n, 4),     opt=(opt_n, 4),     max=(max_n, 4))
    profile.set_shape("voxel_num_points", min=(min_n,),       opt=(opt_n,),       max=(max_n,))
    config.add_optimization_profile(profile)

    print(f"Building engine (FP32, min_n={min_n}, opt_n={opt_n}, max_n={max_n})...")
    serialized = builder.build_serialized_network(network, config)
    if serialized is None:
        raise RuntimeError("Failed to build TensorRT engine.")

    with open(engine_path, "wb") as f:
        f.write(serialized)

    print("Saved TensorRT engine:", engine_path)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--onnx",   required=True)
    ap.add_argument("--engine", default="opencood_latefusion_cav.plan")
    ap.add_argument("--min_n",  type=int, default=1024)
    ap.add_argument("--opt_n",  type=int, default=8192)
    ap.add_argument("--max_n",  type=int, default=40000)
    args = ap.parse_args()

    build_engine(args.onnx, args.engine, args.min_n, args.opt_n, args.max_n)


if __name__ == "__main__":
    main()