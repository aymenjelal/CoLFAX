#include "trt_runner.hpp"

#include <NvInfer.h>
#include <cuda_runtime.h>

#include <fstream>
#include <iostream>
#include <stdexcept>
#include <tuple>
#include <vector>

#define CUDA_CHECK(x) do { \
  cudaError_t err = (x); \
  if (err != cudaSuccess) throw std::runtime_error(std::string("CUDA: ") + cudaGetErrorString(err)); \
} while(0)

namespace {
struct Logger : nvinfer1::ILogger {
  void log(Severity s, const char* msg) noexcept override {
    if (s <= Severity::kWARNING) std::cerr << "[TRT] " << msg << "\n";
  }
} gLogger;

static std::vector<char> read_file(const std::string& p) {
  std::ifstream f(p, std::ios::binary);
  if (!f) throw std::runtime_error("Failed to open: " + p);
  f.seekg(0, std::ios::end);
  size_t n = (size_t)f.tellg();
  f.seekg(0, std::ios::beg);
  std::vector<char> buf(n);
  f.read(buf.data(), n);
  return buf;
}
// The engine's optimization profile has a minimum voxel count (min_n in
// build_trt_engine.py, 1024 by default). Sparse clouds, such as a roadside
// unit or a near-empty frame, can produce fewer voxels than that. Pad by
// repeating voxel 0: the pillar scatter writes the same feature to the same
// BEV cell again, so the network output is unchanged.
std::tuple<torch::Tensor, torch::Tensor, torch::Tensor>
pad_to_min(const torch::Tensor& feat, const torch::Tensor& coord,
           const torch::Tensor& npts, int64_t n_min) {
  const int64_t N = feat.size(0);
  if (N >= n_min) return {feat, coord, npts};
  const int64_t pad = n_min - N;
  if (N == 0) {
    // No voxels at all: one empty pillar at cell (0,0), so the PFN's
    // divide-by-count can't hit zero.
    std::cerr << "[TRT] warning: 0 voxels for this CAV, feeding an empty pillar\n";
    return {torch::zeros({n_min, feat.size(1), feat.size(2)}, feat.options()),
            torch::zeros({n_min, coord.size(1)}, coord.options()),
            torch::ones({n_min}, npts.options())};
  }
  auto idx = torch::zeros({pad}, torch::kLong);
  return {torch::cat({feat,  feat.index_select(0, idx)}).contiguous(),
          torch::cat({coord, coord.index_select(0, idx)}).contiguous(),
          torch::cat({npts,  npts.index_select(0, idx)}).contiguous()};
}

void set_shapes_or_throw(nvinfer1::IExecutionContext* ctx, const char* feat_name,
                         const char* coord_name, const char* npts_name, int64_t N) {
  bool ok = ctx->setInputShape(feat_name,  nvinfer1::Dims3((int)N, 32, 4)) &&
            ctx->setInputShape(coord_name, nvinfer1::Dims{2, {(int)N, 4}}) &&
            ctx->setInputShape(npts_name,  nvinfer1::Dims{1, {(int)N}});
  if (!ok)
    throw std::runtime_error("setInputShape rejected N=" + std::to_string(N) +
                             " (outside the engine's optimization profile)");
}
} // namespace

struct TRTRunner::Impl {
  nvinfer1::IRuntime*          runtime = nullptr;
  nvinfer1::ICudaEngine*       engine  = nullptr;
  nvinfer1::IExecutionContext* ctx     = nullptr;

  cudaStream_t stream = nullptr;

  int64_t n_max = 0;
  int64_t n_min = 1;   // from the engine's optimization profile (kMIN)

  // TRT10: use tensor names instead of binding indices
  const char* feat_name  = "voxel_features";
  const char* coord_name = "voxel_coords";
  const char* npts_name  = "voxel_num_points";
  const char* psm_name   = "psm";
  const char* rm_name    = "rm";

  void* d_feat  = nullptr;
  void* d_coord = nullptr;
  void* d_npts  = nullptr;
  void* d_psm   = nullptr;
  void* d_rm    = nullptr;

  std::vector<float> h_psm;
  std::vector<float> h_rm;

  int64_t psm_elems = 0;
  int64_t rm_elems  = 0;
  // Output shapes read from the engine, e.g. [1,2,100,176] for the OPV2V
  // +-70.4x+-40 m model or [1,2,80,80] for the V2X-Sim +-32 m model.
  std::vector<int64_t> psm_shape;
  std::vector<int64_t> rm_shape;
};

namespace {
std::vector<int64_t> static_output_shape(nvinfer1::ICudaEngine* engine, const char* name) {
  auto d = engine->getTensorShape(name);
  std::vector<int64_t> shape;
  int64_t n = 1;
  for (int k = 0; k < d.nbDims; ++k) {
    if (d.d[k] <= 0)
      throw std::runtime_error(std::string("Output ") + name +
                               " has a dynamic dimension; expected a static shape");
    shape.push_back(d.d[k]);
    n *= d.d[k];
  }
  if (shape.size() != 4 || shape[0] != 1)
    throw std::runtime_error(std::string("Output ") + name + " must be [1,C,H,W]");
  return shape;
}
} // namespace

TRTRunner::TRTRunner(const std::string& plan_path, int64_t n_max) : impl_(new Impl), N_(n_max) {
  impl_->n_max = n_max;

  auto blob = read_file(plan_path);

  impl_->runtime = nvinfer1::createInferRuntime(gLogger);
  if (!impl_->runtime) throw std::runtime_error("createInferRuntime failed");

  impl_->engine = impl_->runtime->deserializeCudaEngine(blob.data(), blob.size());
  if (!impl_->engine) throw std::runtime_error("deserializeCudaEngine failed");

  impl_->ctx = impl_->engine->createExecutionContext();
  if (!impl_->ctx) throw std::runtime_error("createExecutionContext failed");

  CUDA_CHECK(cudaStreamCreate(&impl_->stream));

  // TRT10: validate tensor names exist in engine
  auto check_tensor = [&](const char* name) {
    // getTensorIOMode throws / returns NONE if tensor doesn't exist
    auto mode = impl_->engine->getTensorIOMode(name);
    if (mode == nvinfer1::TensorIOMode::kNONE)
      throw std::runtime_error(std::string("Tensor not found in engine: ") + name);
  };

  check_tensor(impl_->feat_name);
  check_tensor(impl_->coord_name);
  check_tensor(impl_->npts_name);
  check_tensor(impl_->psm_name);
  check_tensor(impl_->rm_name);

  {
    auto mn = impl_->engine->getProfileShape(impl_->feat_name, 0,
                                             nvinfer1::OptProfileSelector::kMIN);
    if (mn.nbDims > 0 && mn.d[0] > 0) impl_->n_min = mn.d[0];
    std::cerr << "[TRT] profile min voxels = " << impl_->n_min
              << " (smaller inputs are padded)\n";
  }

  // Allocate device buffers at n_max
  CUDA_CHECK(cudaMalloc(&impl_->d_feat,  (size_t)(n_max * 32 * 4) * sizeof(float)));
  CUDA_CHECK(cudaMalloc(&impl_->d_coord, (size_t)(n_max * 4)      * sizeof(int32_t)));
  CUDA_CHECK(cudaMalloc(&impl_->d_npts,  (size_t)(n_max)           * sizeof(int32_t)));

  impl_->psm_shape = static_output_shape(impl_->engine, impl_->psm_name);
  impl_->rm_shape  = static_output_shape(impl_->engine, impl_->rm_name);
  if (impl_->psm_shape[2] != impl_->rm_shape[2] || impl_->psm_shape[3] != impl_->rm_shape[3])
    throw std::runtime_error("psm and rm spatial sizes differ");
  impl_->psm_elems = impl_->psm_shape[0] * impl_->psm_shape[1] * impl_->psm_shape[2] * impl_->psm_shape[3];
  impl_->rm_elems  = impl_->rm_shape[0]  * impl_->rm_shape[1]  * impl_->rm_shape[2]  * impl_->rm_shape[3];

  CUDA_CHECK(cudaMalloc(&impl_->d_psm, (size_t)impl_->psm_elems * sizeof(float)));
  CUDA_CHECK(cudaMalloc(&impl_->d_rm,  (size_t)impl_->rm_elems  * sizeof(float)));

  impl_->h_psm.resize((size_t)impl_->psm_elems);
  impl_->h_rm.resize((size_t)impl_->rm_elems);

  // TRT10: print tensor info using getNbIOTensors / getIOTensorName
  int32_t nb = impl_->engine->getNbIOTensors();
  for (int i = 0; i < nb; ++i) {
    const char* name = impl_->engine->getIOTensorName(i);
    auto dims = impl_->engine->getTensorShape(name);
    auto mode = impl_->engine->getTensorIOMode(name);
    bool is_input = (mode == nvinfer1::TensorIOMode::kINPUT);
    std::cerr << "[TRT] tensor[" << i << "] " << name
              << (is_input ? " IN " : " OUT ")
              << " dims=[";
    for (int k = 0; k < dims.nbDims; k++)
      std::cerr << dims.d[k] << (k+1 < dims.nbDims ? "," : "");
    std::cerr << "]\n";
  }
}

TRTRunner::~TRTRunner() {
  if (!impl_) return;
  if (impl_->d_feat)  cudaFree(impl_->d_feat);
  if (impl_->d_coord) cudaFree(impl_->d_coord);
  if (impl_->d_npts)  cudaFree(impl_->d_npts);
  if (impl_->d_psm)   cudaFree(impl_->d_psm);
  if (impl_->d_rm)    cudaFree(impl_->d_rm);
  if (impl_->stream)  cudaStreamDestroy(impl_->stream);
  // TRT10: use delete instead of ->destroy()
  delete impl_->ctx;
  delete impl_->engine;
  delete impl_->runtime;
  delete impl_;
  impl_ = nullptr;
}

TRTOut TRTRunner::infer(const torch::Tensor& feat_in,
                        const torch::Tensor& coord_in,
                        const torch::Tensor& npts_in) {
  auto [feat, coord, npts] = pad_to_min(feat_in, coord_in, npts_in, impl_->n_min);

  if (feat.device().is_cuda() || coord.device().is_cuda() || npts.device().is_cuda())
    throw std::runtime_error("TRTRunner::infer expects CPU tensors");

  if (feat.dtype()  != torch::kFloat32 ||
      coord.dtype() != torch::kInt32   ||
      npts.dtype()  != torch::kInt32)
    throw std::runtime_error("Input dtypes must be: feat=float32, coord=int32, npts=int32");

  int64_t N = feat.size(0);

  if (N > impl_->n_max)
    throw std::runtime_error("N=" + std::to_string(N) +
                             " exceeds n_max=" + std::to_string(impl_->n_max));

  if (feat.sizes()  != torch::IntArrayRef({N, 32, 4}))
    throw std::runtime_error("feat must be [N,32,4]");
  if (coord.sizes() != torch::IntArrayRef({N, 4}))
    throw std::runtime_error("coord must be [N,4]");
  if (npts.sizes()  != torch::IntArrayRef({N}))
    throw std::runtime_error("npts must be [N]");

  // TRT10: setInputShape by tensor name
  set_shapes_or_throw(impl_->ctx, impl_->feat_name, impl_->coord_name, impl_->npts_name, N);

  // TRT10: set tensor addresses instead of bindings array
  impl_->ctx->setTensorAddress(impl_->feat_name,  impl_->d_feat);
  impl_->ctx->setTensorAddress(impl_->coord_name, impl_->d_coord);
  impl_->ctx->setTensorAddress(impl_->npts_name,  impl_->d_npts);
  impl_->ctx->setTensorAddress(impl_->psm_name,   impl_->d_psm);
  impl_->ctx->setTensorAddress(impl_->rm_name,    impl_->d_rm);

  // H2D
  CUDA_CHECK(cudaMemcpyAsync(impl_->d_feat, feat.data_ptr<float>(),
                             (size_t)(N * 32 * 4) * sizeof(float),
                             cudaMemcpyHostToDevice, impl_->stream));
  CUDA_CHECK(cudaMemcpyAsync(impl_->d_coord, coord.data_ptr<int32_t>(),
                             (size_t)(N * 4) * sizeof(int32_t),
                             cudaMemcpyHostToDevice, impl_->stream));
  CUDA_CHECK(cudaMemcpyAsync(impl_->d_npts, npts.data_ptr<int32_t>(),
                             (size_t)(N) * sizeof(int32_t),
                             cudaMemcpyHostToDevice, impl_->stream));

  // TRT10: enqueueV3 (no bindings array, no event arg)
  bool ok = impl_->ctx->enqueueV3(impl_->stream);
  if (!ok) throw std::runtime_error("enqueueV3 failed");

  // D2H
  CUDA_CHECK(cudaMemcpyAsync(impl_->h_psm.data(), impl_->d_psm,
                             (size_t)impl_->psm_elems * sizeof(float),
                             cudaMemcpyDeviceToHost, impl_->stream));
  CUDA_CHECK(cudaMemcpyAsync(impl_->h_rm.data(), impl_->d_rm,
                             (size_t)impl_->rm_elems * sizeof(float),
                             cudaMemcpyDeviceToHost, impl_->stream));
  CUDA_CHECK(cudaStreamSynchronize(impl_->stream));

  auto psm = torch::from_blob(impl_->h_psm.data(), impl_->psm_shape, torch::kFloat32).clone();
  auto rm  = torch::from_blob(impl_->h_rm.data(),  impl_->rm_shape,  torch::kFloat32).clone();

  return TRTOut{psm, rm};
}

void TRTRunner::infer_async(const torch::Tensor& feat_in,
                             const torch::Tensor& coord_in,
                             const torch::Tensor& npts_in) {
    // Kept as members: the async H2D copies read these after we return.
    std::tie(pad_feat_, pad_coord_, pad_npts_) =
        pad_to_min(feat_in, coord_in, npts_in, impl_->n_min);
    const auto& feat = pad_feat_;
    const auto& coord = pad_coord_;
    const auto& npts = pad_npts_;
    if (feat.device().is_cuda() || coord.device().is_cuda() || npts.device().is_cuda())
      throw std::runtime_error("TRTRunner::infer expects CPU tensors");

    if (feat.dtype()  != torch::kFloat32 ||
        coord.dtype() != torch::kInt32   ||
        npts.dtype()  != torch::kInt32)
      throw std::runtime_error("Input dtypes must be: feat=float32, coord=int32, npts=int32");

    int64_t N = feat.size(0);

    if (N > impl_->n_max)
      throw std::runtime_error("N=" + std::to_string(N) +
                              " exceeds n_max=" + std::to_string(impl_->n_max));

    if (feat.sizes()  != torch::IntArrayRef({N, 32, 4}))
      throw std::runtime_error("feat must be [N,32,4]");
    if (coord.sizes() != torch::IntArrayRef({N, 4}))
      throw std::runtime_error("coord must be [N,4]");
    if (npts.sizes()  != torch::IntArrayRef({N}))
      throw std::runtime_error("npts must be [N]");

    // TRT10: setInputShape by tensor name
    set_shapes_or_throw(impl_->ctx, impl_->feat_name, impl_->coord_name, impl_->npts_name, N);

    // TRT10: set tensor addresses instead of bindings array
    impl_->ctx->setTensorAddress(impl_->feat_name,  impl_->d_feat);
    impl_->ctx->setTensorAddress(impl_->coord_name, impl_->d_coord);
    impl_->ctx->setTensorAddress(impl_->npts_name,  impl_->d_npts);
    impl_->ctx->setTensorAddress(impl_->psm_name,   impl_->d_psm);
    impl_->ctx->setTensorAddress(impl_->rm_name,    impl_->d_rm);

    // H2D
    CUDA_CHECK(cudaMemcpyAsync(impl_->d_feat, feat.data_ptr<float>(),
                              (size_t)(N * 32 * 4) * sizeof(float),
                              cudaMemcpyHostToDevice, impl_->stream));
    CUDA_CHECK(cudaMemcpyAsync(impl_->d_coord, coord.data_ptr<int32_t>(),
                              (size_t)(N * 4) * sizeof(int32_t),
                              cudaMemcpyHostToDevice, impl_->stream));
    CUDA_CHECK(cudaMemcpyAsync(impl_->d_npts, npts.data_ptr<int32_t>(),
                              (size_t)(N) * sizeof(int32_t),
                              cudaMemcpyHostToDevice, impl_->stream));

    // TRT10: enqueueV3 (no bindings array, no event arg)
    bool ok = impl_->ctx->enqueueV3(impl_->stream);
    if (!ok) throw std::runtime_error("enqueueV3 failed");

    // D2H
    CUDA_CHECK(cudaMemcpyAsync(impl_->h_psm.data(), impl_->d_psm,
                              (size_t)impl_->psm_elems * sizeof(float),
                              cudaMemcpyDeviceToHost, impl_->stream));
    CUDA_CHECK(cudaMemcpyAsync(impl_->h_rm.data(), impl_->d_rm,
                              (size_t)impl_->rm_elems * sizeof(float),
                              cudaMemcpyDeviceToHost, impl_->stream));
}

TRTOut TRTRunner::sync_and_get() {
    CUDA_CHECK(cudaStreamSynchronize(impl_->stream));
    auto psm = torch::from_blob(impl_->h_psm.data(), impl_->psm_shape, torch::kFloat32).clone();
    auto rm  = torch::from_blob(impl_->h_rm.data(),  impl_->rm_shape,  torch::kFloat32).clone();
    return TRTOut{psm, rm};
}
const std::vector<int64_t>& TRTRunner::psm_shape() const { return impl_->psm_shape; }
const std::vector<int64_t>& TRTRunner::rm_shape()  const { return impl_->rm_shape; }