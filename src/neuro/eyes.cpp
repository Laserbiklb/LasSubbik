#include "eyes.h"
#include "files.h"

namespace neuro {

void Eyes::load(Room &r) const {
    r.load(m_folder / "det" / "inference.onnx");
    r.load(m_folder / "rec" / "inference.onnx");
}

std::vector<core::Cell> Eyes::find(Room &r, const core::Dots &s) const {
    if (s.w < 8 || s.h < 8) return {};
    int w = 0, h = 0;
    const std::vector<float> x = core::forFinding(s, w, h);
    const Tensor in({1, 3, h, w}, x);
    const auto model = r.load(m_folder / "det" / "inference.onnx");
    const Tensor y = std::move(model->run({{"x", in}}, {{model->outs.at(0).name}}).at(0).value);
    if (y.type != Type::Float || y.count() != std::size_t(w) * std::size_t(h)) throw std::runtime_error("поиск строк ответил не той таблицей");
    return core::linesIn(y.as<float>(), w, s.w, s.h);
}

std::vector<core::ReadLine> Eyes::read(Room &r, const core::Dots &s, double sure) const { return read(r, s, find(r, s), sure); }

std::vector<core::ReadLine> Eyes::read(Room &r, const core::Dots &s, const std::vector<core::Cell> &where, double sure) const {
    if (!m_letters.count()) {
        std::string yml;
        if (core::readFile(m_folder / "rec" / "inference.yml", yml) == core::Error::None) m_letters = core::Letters::parse(yml);
        if (!m_letters.count()) throw std::runtime_error("нет алфавита для чтения");
    }
    std::vector<core::ReadLine> all;
    for (const core::Cell &c : where) {
        r.check();
        int w = 0;
        const std::vector<float> x = core::forReading(core::cut(s, c), w);
        const Tensor in({1, 3, core::kLineHigh, w}, x);
        const auto model = r.load(m_folder / "rec" / "inference.onnx");
        const Tensor y = std::move(model->run({{"x", in}}, {{model->outs.at(0).name}}).at(0).value);
        if (y.type != Type::Float || y.dims.size() != 3 || y.dims[2] != std::int64_t(m_letters.count())) throw std::runtime_error("алфавит не подходит к нейросети");
        core::Letters::Said t = m_letters.said(y.as<float>(), int(y.dims[1]));
        if (t.sure >= sure && !t.text.empty()) all.push_back({c, std::move(t.text), t.sure});
    }
    return all;
}

Sight realSight(const std::filesystem::path &folder) {
    const auto eyes = std::make_shared<Eyes>(folder);
    return {[eyes](Room &r) { eyes->load(r); }, [eyes](Room &r, const core::Dots &s, double sure) { return eyes->read(r, s, sure); }, [eyes](Room &r, const core::Dots &s) { return eyes->find(r, s); },
            [eyes](Room &r, const core::Dots &s, const std::vector<core::Cell> &where, double sure) { return eyes->read(r, s, where, sure); }};
}

}  // namespace neuro
