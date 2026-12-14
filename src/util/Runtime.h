#pragma once

#include <string>

namespace util {

// Copies the matching ONNX Runtime variant next to the executable before the
// runtime is delay-loaded: CUDA/TensorRT on an NVIDIA GPU, DirectML anywhere
// else. Both variants live in runtimes\<dml|gpu> next to the executable.
bool PrepareOnnxRuntime(std::wstring& status);

}
