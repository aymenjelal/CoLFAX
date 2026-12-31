#pragma once
#include <string>
#include <vector>
#include <torch/torch.h>

struct TRTOut {
  torch::Tensor psm;  // [1,2,H,W] float32 CPU (H,W from the engine)
  torch::Tensor rm;   // [1,14,H,W] float32 CPU
};

class TRTRunner {
public:
  TRTRunner(const std::string& plan_path, int64_t n_max = 40000);
  ~TRTRunner();

  // Inputs are CPU tensors (already padded to N)
  TRTOut infer(const torch::Tensor& feat,  // [N,32,4] float32 CPU
               const torch::Tensor& coord, // [N,4] int32 CPU
               const torch::Tensor& npts); // [N] int32 CPU
              
  void infer_async(const torch::Tensor& feat,
                 const torch::Tensor& coord,
                 const torch::Tensor& npts);
  TRTOut sync_and_get();

  int64_t N() const { return N_; }
  // Output shapes as built into the engine, [1,C,H,W].
  const std::vector<int64_t>& psm_shape() const;
  const std::vector<int64_t>& rm_shape() const;

private:
  struct Impl;
  Impl* impl_;
  int64_t N_;
  // Inputs padded up to the engine's minimum voxel count, kept alive until
  // the async H2D copies issued by infer_async() complete.
  torch::Tensor pad_feat_, pad_coord_, pad_npts_;
};