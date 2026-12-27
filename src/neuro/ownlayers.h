#pragma once
// Свои слои для ONNX Runtime: раздел «las»
#include <onnxruntime_cxx_api.h>

namespace neuro {
void addOwnLayers(Ort::SessionOptions &o);         // слои живут, пока живёт помощник
}
