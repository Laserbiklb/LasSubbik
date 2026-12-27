// Помощник нейросетей: загрузить модель, посчитать, промежуточное оставить на видеокарте. Что это за модели, он не знает.
#include "fourdims.h"
#include "link.h"
#include "ownlayers.h"
#include "talk.h"
#include <windows.h>
#include <dxgi1_4.h>
#include <onnxruntime_cxx_api.h>
#include <dml_provider_factory.h>
#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <sstream>
#include <thread>
#include <unordered_map>

using namespace neuro;
namespace {

bool pour(HANDLE h, void *data, std::size_t size, bool write) {
    for (char *p = static_cast<char *>(data); size;) {
        DWORD n = 0;
        const DWORD want = DWORD(size > (1u << 20) ? 1u << 20 : size);
        if (!(write ? WriteFile(h, p, want, &n, nullptr) : ReadFile(h, p, want, &n, nullptr)) || !n) return false;
        p += n;
        size -= n;
    }
    return true;
}

struct Card { std::string name; std::uint32_t vendor = 0; std::uint64_t own = 0; int index = 0; };
std::vector<Card> cards() {
    std::vector<Card> r;
    IDXGIFactory1 *f = nullptr;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&f)))) return r;
    IDXGIAdapter1 *a = nullptr;
    for (UINT i = 0; f->EnumAdapters1(i, &a) == S_OK; ++i) {
        DXGI_ADAPTER_DESC1 d;
        if (SUCCEEDED(a->GetDesc1(&d)) && !(d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) {
            char name[512] = {};
            WideCharToMultiByte(CP_UTF8, 0, d.Description, -1, name, sizeof name - 1, nullptr, nullptr);
            r.push_back({name, d.VendorId, d.DedicatedVideoMemory, int(i)});
        }
        a->Release();
    }
    f->Release();
    return r;
}

// Сколько видеопамяти Windows ещё отведёт этому помощнику, байт; 0 — неизвестно
std::uint64_t videoLeft(int card) {
    std::uint64_t left = 0;
    IDXGIFactory1 *f = nullptr;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&f)))) return 0;
    IDXGIAdapter1 *a = nullptr;
    if (f->EnumAdapters1(UINT(card), &a) == S_OK) {
        IDXGIAdapter3 *x = nullptr;
        DXGI_QUERY_VIDEO_MEMORY_INFO m{};
        if (SUCCEEDED(a->QueryInterface(IID_PPV_ARGS(&x)))) {
            if (SUCCEEDED(x->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &m)) && m.Budget > m.CurrentUsage) left = m.Budget - m.CurrentUsage;
            x->Release();
        }
        a->Release();
    }
    f->Release();
    return left;
}

ONNXTensorElementDataType kindOf(Type t) { return ONNXTensorElementDataType(std::uint32_t(t)); }

struct Model {
    Ort::Session session{nullptr};
    std::vector<std::string> ins, outs;
    int card = -1;                                 // −1 — процессор
    bool cuda = false;
};

class Net {
public:
    explicit Net(HANDLE stop) : m_env(ORT_LOGGING_LEVEL_FATAL, "neuro"), m_cpu(Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault)), m_stop(stop) { m_env.DisableTelemetryEvents(); }

    void answer(Order order, Reader &in, Writer &out) {
        switch (order) {
        case Order::Cards: {
            const auto all = cards();
            out.num(std::uint32_t(all.size()));
            for (const Card &c : all) { out.text(c.name); out.num(c.vendor); out.num(c.own); out.num(std::int32_t(c.index)); }
            return;
        }
        case Order::Load: return load(in, out);
        case Order::Run: return run(in, out);
        case Order::Steps: return steps(in, out);
        case Order::Cuda: {
            std::string why;
            const bool on = cuda(in.text(), why);
            out.num(std::uint8_t(on));
            out.text(why);
            return;
        }
        case Order::Drop: for (auto n = in.num<std::uint32_t>(); n; --n) m_kept.erase(in.num<std::uint64_t>()); return;
        case Order::Unload: { const auto id = in.num<std::uint32_t>(); m_models.erase(id); m_talks.erase(id); return; }
        case Order::Talk: {
            Talk::Setup s;
            s.text = in.text();
            s.sound = in.text();
            const int card = in.num<std::int32_t>();
            s.threads = in.num<std::int32_t>();
            s.room = in.num<std::int32_t>();
            if (card >= 0) {
                for (const Card &c : cards()) if (c.index == card) s.card = c.name;
                if (s.card.empty()) throw std::runtime_error("нет такой видеокарты");
            }
            const auto id = ++m_model;
            m_talks.emplace(id, std::make_unique<Talk>(s, m_stop));
            out.num(id);
            return;
        }
        case Order::Ask: {
            Talk &t = talk(in);
            const std::string text = in.text();
            const auto n = in.num<std::uint32_t>();
            std::vector<float> sound(n);
            if (n) std::memcpy(sound.data(), in.raw(n * 4ull), n * 4ull);
            out.num(t.ask(text, sound, in.num<std::uint32_t>()));
            return;
        }
        case Order::Read: out.num(talk(in).read()); return;
        case Order::Write: {
            Talk &t = talk(in);
            std::string text;
            out.num(std::uint8_t(t.write(in.num<std::uint32_t>(), text)));
            out.text(text);
            return;
        }
        }
        throw std::runtime_error("незнакомая команда");
    }

private:
    Talk &talk(Reader &in) {
        const auto i = m_talks.find(in.num<std::uint32_t>());
        if (i == m_talks.end()) throw std::runtime_error("нет такой модели");
        return *i->second;
    }
    void load(Reader &in, Writer &out) {
        const std::string path = in.text();
        const int card = in.num<std::int32_t>(), threads = in.num<std::int32_t>();
        Ort::SessionOptions o;
        o.SetGraphOptimizationLevel(ORT_ENABLE_ALL);
        addOwnLayers(o);
        // Картинка всегда одна. Пока это не сказано, LaMa держит тысячи действий над размерами и запускается полминуты
        const std::filesystem::path file(std::u8string(path.begin(), path.end()));
        const auto fix = [&](const char *name, std::int64_t n) { Ort::ThrowOnError(Ort::GetApi().AddFreeDimensionOverrideByName(o, name, n)); };
        const bool windows = file.filename() == L"segmentation_model.onnx", prints = file.filename() == L"embedding_model.onnx";        // «Кто говорит»
        fix("batch", windows ? kVoiceWindows : 1);
        if (windows) fix("samples", 160000);
        if (prints) { fix("voice", kVoicePrints); fix("fbank_frames", 998); fix("frames", 589); }
        for (auto n = in.num<std::uint32_t>(); n; --n) { const std::string name = in.text(); fix(name.c_str(), in.num<std::int64_t>()); }
        const bool apart = in.num<std::uint8_t>() != 0, viaCuda = in.num<std::uint8_t>() != 0;
        if (viaCuda && !m_cuda) throw std::runtime_error("дополнение CUDA не подключено");
        if (apart) {
            o.AddConfigEntry("ep.dml.disable_graph_fusion", "1");
            // Веса отдельным файлом — нейросеть больше 2 ГБ или около того
            if (card < 0 && std::filesystem::exists(std::filesystem::path(file) += ".data")) o.SetGraphOptimizationLevel(ORT_DISABLE_ALL);        // процессор разворачивает половинные числа в полные: большой нейросети нужно вдвое больше памяти
        }
        if (card >= 0) {
            o.DisableMemPattern();
            o.SetExecutionMode(ORT_SEQUENTIAL);
        }
        if (viaCuda) {
            // Память — ровно сколько нужно и не больше, чем Windows отводит: лишнее ушло бы в обычную память, и ПК бы завис
            std::unordered_map<std::string, std::string> how{{"arena_extend_strategy", "kSameAsRequested"}, {"cudnn_conv_algo_search", "HEURISTIC"}};
            if (const std::uint64_t left = videoLeft(card)) how["gpu_mem_limit"] = std::to_string(left);
            o.AppendExecutionProvider_V2(m_env, {*m_cuda}, how);
            if (threads > 0) o.SetIntraOpNumThreads(threads);              // избирательный проход считает процессор
        } else if (card >= 0) {
            const OrtDmlApi *dml = nullptr;
            Ort::ThrowOnError(Ort::GetApi().GetExecutionProviderApi("DML", ORT_API_VERSION, reinterpret_cast<const void **>(&dml)));
            Ort::ThrowOnError(dml->SessionOptionsAppendExecutionProvider_DML(o, card));
        } else if (threads > 0) o.SetIntraOpNumThreads(threads);
        Model m;
        m.card = card;
        m.cuda = viaCuda;
        std::string whole;                         // переписанная; живёт, пока модель загружается
        if (const bool lama = card >= 0 && !viaCuda && file.filename() == L"lama_fp32.onnx"; lama || prints) {
            std::ifstream f(file, std::ios::binary);
            whole.resize(std::size_t(std::filesystem::file_size(file)));
            if (!f.read(whole.data(), std::streamsize(whole.size())) || !(lama ? fourDims(whole) > 0 : manyPrints(whole))) whole.clear();
        }
        m.session = whole.empty() ? Ort::Session(m_env, file.c_str(), o) : Ort::Session(m_env, whole.data(), whole.size(), o);
        Ort::AllocatorWithDefaultOptions a;
        const auto tell = [&](std::size_t n, bool input) {
            out.num(std::uint32_t(n));
            for (std::size_t i = 0; i < n; ++i) {
                const std::string name = (input ? m.session.GetInputNameAllocated(i, a) : m.session.GetOutputNameAllocated(i, a)).get();
                const auto info = input ? m.session.GetInputTypeInfo(i) : m.session.GetOutputTypeInfo(i);
                const auto t = info.GetTensorTypeAndShapeInfo();
                out.text(name);
                out.num(std::uint32_t(t.GetElementType()));
                out.dims(t.GetShape());
                (input ? m.ins : m.outs).push_back(name);
            }
        };
        const std::uint32_t id = ++m_model;
        out.num(id);
        tell(m.session.GetInputCount(), true);
        tell(m.session.GetOutputCount(), false);
        m_models.emplace(id, std::move(m));
    }

    // Кадр за кадром: прошлое — в state. Начальное состояние лежит в самом файле модели
    void steps(Reader &in, Writer &out) {
        const auto it = m_models.find(in.num<std::uint32_t>());
        if (it == m_models.end()) throw std::runtime_error("нет такой модели");
        Ort::Session &s = it->second.session;
        const std::string name = in.text(), state = in.text(), answer = in.text(), next = in.text();
        const auto dims = in.dims();
        if (dims.size() < 3) throw std::runtime_error("не та таблица");
        const char *raw = in.raw(bytesOf(Type::Float, dims));
        std::vector<float> data(std::size_t(bytesOf(Type::Float, dims)) / 4), done(data.size());
        std::memcpy(data.data(), raw, data.size() * 4);
        const std::size_t lanes = std::size_t(dims[0]), frames = std::size_t(dims[1]), one = data.size() / std::max<std::size_t>(1, lanes * frames);
        std::vector<std::int64_t> step{1, 1};
        step.insert(step.end(), dims.begin() + 2, dims.end());
        Ort::AllocatorWithDefaultOptions a;
        std::int64_t size = 0;
        for (std::size_t i = 0; i < s.GetInputCount(); ++i) if (std::string(s.GetInputNameAllocated(i, a).get()) == state) size = s.GetInputTypeInfo(i).GetTensorTypeAndShapeInfo().GetShape().at(0);
        if (size <= 0) throw std::runtime_error("у модели нет состояния");
        std::vector<float> start(static_cast<std::size_t>(size));
        std::size_t at = 0;
        const Ort::ModelMetadata meta = s.GetModelMetadata();
        for (const char *key : {"erb_norm_init", "spec_norm_init"}) if (const auto text = meta.LookupCustomMetadataMapAllocated(key, a)) {
            std::stringstream list(text.get());
            for (std::string x; std::getline(list, x, ',') && at < start.size();) start[at++] = std::stof(x);
        }
        std::atomic<bool> stop{false};
        std::mutex lock;
        std::string wrong;
        {
            std::vector<std::jthread> all;
            for (std::size_t n = 0; n < lanes; ++n) all.emplace_back([&, n] {
                try {
                    std::vector<float> now = start, then(start.size());
                    const char *const ins[] = {name.c_str(), state.c_str()}, *const outs[] = {answer.c_str(), next.c_str()};
                    const std::int64_t wide[] = {size};
                    for (std::size_t f = 0; f < frames && !stop; ++f) {
                        if (f % 16 == 0 && WaitForSingleObject(m_stop, 0) == WAIT_OBJECT_0) { stop = true; break; }
                        const std::size_t place = (n * frames + f) * one;
                        const Ort::Value x[] = {Ort::Value::CreateTensor<float>(m_cpu, data.data() + place, one, step.data(), step.size()), Ort::Value::CreateTensor<float>(m_cpu, now.data(), now.size(), wide, 1)};
                        Ort::Value y[] = {Ort::Value::CreateTensor<float>(m_cpu, done.data() + place, one, step.data(), step.size()), Ort::Value::CreateTensor<float>(m_cpu, then.data(), then.size(), wide, 1)};
                        s.Run(Ort::RunOptions{nullptr}, ins, x, 2, outs, y, 2);
                        now.swap(then);
                    }
                } catch (const std::exception &e) { std::lock_guard g(lock); wrong = e.what(); stop = true; }
            });
        }
        if (!wrong.empty()) throw std::runtime_error(wrong);
        if (stop) throw std::runtime_error("остановлено");
        out.dims(dims);
        out.raw(done.data(), done.size() * 4);
    }

    void run(Reader &in, Writer &out) {
        const auto it = m_models.find(in.num<std::uint32_t>());
        if (it == m_models.end()) throw std::runtime_error("нет такой модели");
        Model &m = it->second;
        Ort::IoBinding io(m.session);
        std::vector<Ort::Value> held;              // живут, пока идёт счёт
        for (auto n = in.num<std::uint32_t>(); n; --n) {
            const std::string name = in.text();
            if (const auto id = in.num<std::uint64_t>()) {
                const auto k = m_kept.find(id);
                if (k == m_kept.end()) throw std::runtime_error("нет отложенного: " + name);
                io.BindInput(name.c_str(), k->second);
                continue;
            }
            const Type t = in.num<Type>();
            const auto dims = in.dims();
            const std::uint64_t bytes = bytesOf(t, dims);
            const char *data = in.raw(bytes);
            // Своя память с нужным выравниванием: из сообщения числа могут начинаться с любого байта
            Ort::AllocatorWithDefaultOptions a;
            held.push_back(Ort::Value::CreateTensor(a, dims.data(), dims.size(), kindOf(t)));
            if (bytes) std::memcpy(held.back().GetTensorMutableRawData(), data, std::size_t(bytes));
            io.BindInput(name.c_str(), held.back());
        }
        const Ort::MemoryInfo here = m.cuda ? Ort::MemoryInfo("Cuda", OrtDeviceAllocator, 0, OrtMemTypeDefault) : m.card >= 0 ? Ort::MemoryInfo("DML", OrtDeviceAllocator, m.card, OrtMemTypeDefault) : Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
        std::vector<bool> keep;
        for (auto n = in.num<std::uint32_t>(); n; --n) {
            const std::string name = in.text();
            keep.push_back(in.num<std::uint8_t>() != 0);
            io.BindOutput(name.c_str(), keep.back() ? here : m_cpu);
        }

        Ort::RunOptions o;
        // Сторож остановки: будится сразу, как счёт кончился, — иначе каждый вопрос стоил бы лишние миллисекунды
        ResetEvent(m_over);
        std::jthread guard([&] { const HANDLE both[] = {m_over, m_stop}; if (WaitForMultipleObjects(2, both, FALSE, INFINITE) == WAIT_OBJECT_0 + 1) o.SetTerminate(); });
        struct Off { HANDLE h; ~Off() { SetEvent(h); } } off{m_over};
        m.session.Run(o, io);
        // Оставленное на видеокарте возьмёт другая модель, а очередь у каждой своя: без ожидания она прочла бы недописанное
        if (std::find(keep.begin(), keep.end(), true) != keep.end()) io.SynchronizeOutputs();
        auto r = io.GetOutputValues();
        SetEvent(m_over);
        for (std::size_t i = 0; i < r.size(); ++i) {
            const auto t = r[i].GetTensorTypeAndShapeInfo();
            const Type type = Type(std::uint32_t(t.GetElementType()));
            const auto dims = t.GetShape();
            const std::uint64_t bytes = bytesOf(type, dims);
            const std::uint64_t id = keep[i] ? ++m_next : 0;
            out.num(id);
            out.num(type);
            out.dims(dims);
            if (id) m_kept.emplace(id, std::move(r[i]));
            else out.raw(r[i].GetTensorRawData(), std::size_t(bytes));
        }
    }

    // Дополнение CUDA: модуль рядом со своими библиотеками. Не вышло — остаётся DirectML
    bool cuda(const std::string &folder, std::string &why) {
        if (m_cuda) return true;
        try {
            const std::filesystem::path dir(std::u8string(folder.begin(), folder.end()));
            SetDllDirectoryW(dir.c_str());
            m_env.RegisterExecutionProviderLibrary("cuda", (dir / L"onnxruntime_providers_cuda.dll").wstring());
            for (const auto &d : m_env.GetEpDevices()) if (!m_cuda && std::string(d.EpName()) == "CUDAExecutionProvider") m_cuda = d;
            if (!m_cuda) why = "подходящей видеокарты нет";
        } catch (const std::exception &e) { why = e.what(); }
        return m_cuda.has_value();
    }
    std::optional<Ort::ConstEpDevice> m_cuda;
    Ort::Env m_env;
    Ort::MemoryInfo m_cpu;
    HANDLE m_stop, m_over = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    std::map<std::uint32_t, Model> m_models;
    std::map<std::uint32_t, std::unique_ptr<Talk>> m_talks;
    std::map<std::uint64_t, Ort::Value> m_kept;    // отложенное освобождается раньше моделей
    std::uint32_t m_model = 0;
    std::uint64_t m_next = 0;
};

Answer whatWrong(const std::string &text) {
    const auto has = [&](const char *s) { return text.find(s) != std::string::npos; };
    if (has("887A0005") || has("887A0006") || has("887A0007") || has("887A0020") || has("DeviceLost")) return Answer::Lost;
    if (has("8007000E") || has("bad allocation") || has("Failed to allocate") || has("Not enough memory") || has("BFCArena") || has("OutOfDeviceMemory") || has("OutOfHostMemory") || has("failed to allocate") || has("unable to allocate")) return Answer::Memory;
    return Answer::Failed;
}
}  // namespace

int serveNet(HANDLE in, HANDLE out, HANDLE stop) {
    std::optional<Net> net;
    std::vector<char> body;
    for (;;) {
        struct { Order order; std::uint32_t none; std::uint64_t size; } head;
        if (!pour(in, &head, sizeof head, false)) return 0;
        if (head.size > (8ull << 30)) return 3;
        body.resize(std::size_t(head.size));
        if (!pour(in, body.data(), body.size(), false)) return 0;
        Writer r;
        Answer a = Answer::Ok;
        try {
            if (!net) net.emplace(stop);
            Reader read(body.data(), body.size());
            net->answer(head.order, read, r);
        } catch (const std::exception &e) {
            const std::string text = e.what();
            r.data.assign(text.begin(), text.end());
            a = WaitForSingleObject(stop, 0) == WAIT_OBJECT_0 ? Answer::Stopped : whatWrong(text);
        }
        struct { Answer a; std::uint32_t none; std::uint64_t size; } back{a, 0, r.data.size()};
        if (!pour(out, &back, sizeof back, true) || !pour(out, r.data.data(), r.data.size(), true)) return 0;
    }
}
