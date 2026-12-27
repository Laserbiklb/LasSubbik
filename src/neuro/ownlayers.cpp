#include "ownlayers.h"
#include "statescan.h"
#include <algorithm>
#include <stdexcept>

namespace neuro {
namespace {

struct ScanKernel {
    ScanKernel(const OrtApi &, const OrtKernelInfo *info) : backwards(Ort::ConstKernelInfo(info).GetAttribute<std::int64_t>("backwards") != 0) {}
    bool backwards;
    void Compute(OrtKernelContext *context) {
        Ort::KernelContext k(context);
        const auto in = [&](std::size_t i) { return k.GetInput(i); };
        const auto dims = in(0).GetTensorTypeAndShapeInfo().GetShape(), wide = in(1).GetTensorTypeAndShapeInfo().GetShape(), w = in(2).GetTensorTypeAndShapeInfo().GetShape(), rate = in(4).GetTensorTypeAndShapeInfo().GetShape();
        if (dims.size() != 3 || wide.size() != 3 || w.size() != 2 || rate.size() != 2 || wide[0] != dims[0] || wide[1] != dims[1] || w[1] != dims[2] || rate[0] != dims[2] || rate[1] != kScanStates || wide[2] != w[0] + 2 * kScanStates) throw std::runtime_error("не те таблицы у прохода");
        struct Work { ScanJob j; bool fast; std::int64_t pieces, wide; } work;       // строк мало — делятся и каналы
        work.fast = fastScan();
        ScanJob &j = work.j;
        j.u = in(0).GetTensorData<float>();
        j.params = in(1).GetTensorData<float>();
        j.weight = in(2).GetTensorData<float>();
        j.bias = in(3).GetTensorData<float>();
        j.rate = in(4).GetTensorData<float>();
        j.skip = in(5).GetTensorData<float>();
        j.y = k.GetOutput(0, dims).GetTensorMutableData<float>();
        j.frames = dims[1];
        j.channels = dims[2];
        j.rank = w[0];
        j.backwards = backwards;
        work.pieces = dims[0] >= 32 ? 1 : 8;
        work.wide = (dims[2] / work.pieces + 7) / 8 * 8;
        k.ParallelFor([](void *data, std::size_t i) {
            const Work &x = *static_cast<const Work *>(data);
            const std::int64_t part = std::int64_t(i) % x.pieces, from = std::min(part * x.wide, x.j.channels), to = part + 1 == x.pieces ? x.j.channels : std::min(from + x.wide, x.j.channels);
            if (from < to) scanRow(x.j, std::int64_t(i) / x.pieces, from, to, x.fast);
        }, std::size_t(dims[0] * work.pieces), 0, &work);
    }
};
struct ScanLayer : Ort::CustomOpBase<ScanLayer, ScanKernel> {
    void *CreateKernel(const OrtApi &api, const OrtKernelInfo *info) const { return new ScanKernel(api, info); }
    const char *GetName() const { return "StateScan"; }
    const char *GetExecutionProviderType() const { return "CPUExecutionProvider"; }
    std::size_t GetInputTypeCount() const { return 6; }
    ONNXTensorElementDataType GetInputType(std::size_t) const { return ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT; }
    std::size_t GetOutputTypeCount() const { return 1; }
    ONNXTensorElementDataType GetOutputType(std::size_t) const { return ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT; }
};
}  // namespace

void addOwnLayers(Ort::SessionOptions &o) {
    static const ScanLayer scan;
    static Ort::CustomOpDomain domain = [] { Ort::CustomOpDomain d("las"); d.Add(&scan); return d; }();
    o.Add(domain);
}

}  // namespace neuro
