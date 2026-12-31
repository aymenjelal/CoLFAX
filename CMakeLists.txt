cmake_minimum_required(VERSION 3.16)
project(trt_runner LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# PyTorch's CMake package needs to know where nvcc is.
if(NOT CMAKE_CUDA_COMPILER)
  find_program(NVCC_EXECUTABLE nvcc HINTS /usr/local/cuda/bin)
  if(NVCC_EXECUTABLE)
    set(CMAKE_CUDA_COMPILER "${NVCC_EXECUTABLE}" CACHE FILEPATH "CUDA compiler" FORCE)
  endif()
endif()

find_package(Torch REQUIRED)
find_package(CUDAToolkit REQUIRED)

find_path(TRT_INCLUDE NvInfer.h
  HINTS /usr/include/aarch64-linux-gnu /usr/include/x86_64-linux-gnu REQUIRED)
find_library(NVINFER_LIB nvinfer
  HINTS /usr/lib/aarch64-linux-gnu /usr/lib/x86_64-linux-gnu REQUIRED)

add_library(trt_runner STATIC src/trt_runner.cpp)
target_include_directories(trt_runner PUBLIC src PRIVATE ${TRT_INCLUDE})
target_link_libraries(trt_runner PUBLIC ${TORCH_LIBRARIES} ${NVINFER_LIB} CUDA::cudart)
