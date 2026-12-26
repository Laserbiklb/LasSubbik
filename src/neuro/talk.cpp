#include "talk.h"
#include <llama.h>
#include <mtmd-helper.h>
#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <mutex>
#include <stdexcept>

namespace {
constexpr char kSound[] = "<|звук|>";
constexpr int kBatch = 512;                        // меток за раз: между порциями проверяется остановка

#define LAS_ALL(X) \
    X(ggml_backend_load) X(ggml_backend_load_all_from_path) X(ggml_backend_dev_count) X(ggml_backend_dev_get) X(ggml_backend_dev_type) \
    X(ggml_backend_dev_description) X(ggml_backend_dev_memory) \
    X(llama_backend_init) X(llama_log_set) X(llama_model_default_params) X(llama_context_default_params) X(llama_model_load_from_file) X(llama_model_free) \
    X(llama_init_from_model) X(llama_free) X(llama_get_memory) X(llama_memory_clear) X(llama_model_get_vocab) X(llama_vocab_is_eog) X(llama_vocab_bos) X(llama_token_to_piece) \
    X(llama_batch_ext_init) X(llama_batch_ext_free) X(llama_batch_ext_clear) X(llama_batch_ext_add_token) X(llama_batch_ext_set_pos) \
    X(llama_batch_ext_set_output_logits) X(llama_process) X(llama_sampler_init_greedy) X(llama_sampler_sample) X(llama_sampler_free) X(llama_tokenize) \
    X(mtmd_helper_log_set) X(mtmd_context_params_default) X(mtmd_init_from_file) X(mtmd_free) X(mtmd_support_audio) X(mtmd_get_audio_sample_rate) \
    X(mtmd_bitmap_init_from_audio) X(mtmd_bitmap_free) X(mtmd_input_chunks_init) X(mtmd_input_chunks_free) X(mtmd_input_chunks_size) X(mtmd_input_chunks_get) \
    X(mtmd_tokenize) X(mtmd_helper_get_n_tokens) X(mtmd_helper_eval_chunk_single)

// Что llama.cpp говорит об ошибках: сами функции отвечают только «не вышло»
std::mutex g_lock;
std::string g_said;
void listen(ggml_log_level level, const char *text, void *) {
    static thread_local bool error = false;
    if (level != GGML_LOG_LEVEL_CONT) error = level == GGML_LOG_LEVEL_ERROR;
    if (!error) return;
    std::lock_guard g(g_lock);
    if (g_said.size() < 4000) g_said += text;
}
[[noreturn]] void fail(const std::string &what) {
    std::lock_guard g(g_lock);
    std::string s = what + (g_said.empty() ? "" : ": " + g_said);
    while (!s.empty() && s.back() == '\n') s.pop_back();
    g_said.clear();
    throw std::runtime_error(s);
}
void quiet() { std::lock_guard g(g_lock); g_said.clear(); }
std::string utf8(const std::filesystem::path &p) { const auto s = p.u8string(); return {s.begin(), s.end()}; }

struct Api {
#define X(f) decltype(&::f) f = nullptr;
    LAS_ALL(X)
#undef X
    std::filesystem::path dir;
    bool cards = false;

    Api() {
        wchar_t self[32768];
        GetModuleFileNameW(nullptr, self, DWORD(std::size(self)));
        dir = std::filesystem::path(self).parent_path() / L"llama";
        HMODULE all[4];
        const wchar_t *names[] = {L"ggml-base.dll", L"ggml.dll", L"llama.dll", L"mtmd.dll"};
        for (int i = 0; i < 4; ++i) {
            all[i] = LoadLibraryExW((dir / names[i]).c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
            if (!all[i]) fail("нет библиотеки " + utf8(names[i]) + ", ошибка " + std::to_string(GetLastError()));
        }
#define X(f) for (HMODULE h : all) if (!f) f = reinterpret_cast<decltype(f)>(reinterpret_cast<void *>(GetProcAddress(h, #f))); if (!f) fail("в библиотеках нет " #f);
        LAS_ALL(X)
#undef X
        llama_log_set(listen, nullptr);
        mtmd_helper_log_set(listen, nullptr);
        ggml_backend_load_all_from_path(utf8(dir).c_str());        // здесь только процессор: видеокарта — в своей папке
        llama_backend_init();
    }
    // Видеокарта с этим именем. Имена у Windows и у драйвера бывают разной длины
    ggml_backend_dev_t card(const std::string &name) {
        if (!cards) {
            // Веса — только в памяти, которую процессор не видит: на RTX 3050 Ti распознавание на четверть быстрее
            _putenv_s("GGML_VK_DISABLE_HOST_VISIBLE_VIDMEM", "1");
            if (!ggml_backend_load(utf8(dir / L"vulkan" / L"ggml-vulkan.dll").c_str())) fail("Vulkan не загрузился");
            cards = true;
        }
        ggml_backend_dev_t like = nullptr;
        for (std::size_t i = 0; i < ggml_backend_dev_count(); ++i) {
            const auto d = ggml_backend_dev_get(i);
            const auto type = ggml_backend_dev_type(d);
            if (type != GGML_BACKEND_DEVICE_TYPE_GPU && type != GGML_BACKEND_DEVICE_TYPE_IGPU) continue;
            const std::string s = ggml_backend_dev_description(d);
            if (s == name) return d;
            if (!like && !s.empty() && (s.find(name) != std::string::npos || name.find(s) != std::string::npos)) like = d;
        }
        if (!like) fail("Vulkan не видит видеокарту " + name);
        return like;
    }
};
Api &api() { static Api a; return a; }
bool asked(HANDLE stop) { return WaitForSingleObject(stop, 0) == WAIT_OBJECT_0; }
}  // namespace

struct Talk::Inside {
    Api &a = api();
    HANDLE stop = nullptr;
    llama_model *model = nullptr;
    llama_context *context = nullptr;
    mtmd_context *ears = nullptr;
    llama_sampler *choose = nullptr;
    llama_batch_ext *batch = nullptr;
    mtmd_input_chunks *question = nullptr;         // у слушающей — куски вопроса
    std::vector<llama_token> words;                // у остальных — метки вопроса
    std::size_t next = 0;
    llama_pos at = 0;
    std::uint32_t left = 0;                        // сколько ещё можно написать
    int room = 0;
    bool ready = false;                            // вопрос прочитан

    ~Inside() {
        if (question) a.mtmd_input_chunks_free(question);
        if (batch) a.llama_batch_ext_free(batch);
        if (choose) a.llama_sampler_free(choose);
        if (ears) a.mtmd_free(ears);
        if (context) a.llama_free(context);
        if (model) a.llama_model_free(model);
    }
    void feed(const llama_token *t, std::size_t n, bool last) {
        a.llama_batch_ext_clear(batch);
        for (std::size_t i = 0; i < n; ++i) {
            const auto id = a.llama_batch_ext_add_token(batch, 0, t[i]);
            if (id < 0) fail("метка не принята");
            const llama_pos p = at + llama_pos(i);
            a.llama_batch_ext_set_pos(batch, id, &p);
            if (last && i + 1 == n) a.llama_batch_ext_set_output_logits(batch, id, true);
        }
        if (a.llama_process(context, LLAMA_PROCESS_TYPE_DECODE, batch)) fail("счёт не вышел");
        at += llama_pos(n);
    }
};

Talk::Talk(const Setup &s, HANDLE stop) : m(std::make_unique<Inside>()) {
    quiet();
    Api &a = m->a;
    m->stop = stop;
    m->room = s.room;
    ggml_backend_dev_t devices[] = {s.card.empty() ? nullptr : a.card(s.card), nullptr};
    const bool gpu = devices[0] != nullptr;
    auto p = a.llama_model_default_params();
    p.devices = devices;
    p.n_gpu_layers = gpu ? -1 : 0;
    p.split_mode = LLAMA_SPLIT_MODE_NONE;
    p.progress_callback = [](float, void *h) { return !asked(h); };
    p.progress_callback_user_data = stop;
    m->model = a.llama_model_load_from_file(s.text.c_str(), p);
    if (!m->model) fail("модель не загрузилась");
    auto c = a.llama_context_default_params();
    c.n_ctx = std::uint32_t(s.room);
    c.n_batch = c.n_ubatch = kBatch;
    c.n_threads = c.n_threads_batch = s.threads;
    c.offload_kqv = c.op_offload = gpu;
    c.no_perf = true;
    c.abort_callback = [](void *h) { return asked(h); };
    c.abort_callback_data = stop;
    m->context = a.llama_init_from_model(m->model, c);
    if (!m->context) fail("не хватило места под разговор");
    m->batch = a.llama_batch_ext_init(m->context);
    m->choose = a.llama_sampler_init_greedy();
    if (s.sound.empty()) return;
    auto e = a.mtmd_context_params_default();
    e.use_gpu = gpu;
    e.device = devices[0];
    e.print_timings = false;
    e.n_threads = s.threads;
    e.media_marker = kSound;
    e.warmup = false;
    e.progress_callback = p.progress_callback;
    e.progress_callback_user_data = stop;
    m->ears = a.mtmd_init_from_file(s.sound.c_str(), m->model, e);
    if (!m->ears) fail("звуковая часть не загрузилась");
    if (!a.mtmd_support_audio(m->ears) || a.mtmd_get_audio_sample_rate(m->ears) != 16000) fail("эта модель не слушает звук 16 кГц");
}
Talk::~Talk() = default;

std::uint32_t Talk::ask(const std::string &text, const std::vector<float> &sound, std::uint32_t most) {
    quiet();
    Api &a = m->a;
    a.llama_memory_clear(a.llama_get_memory(m->context), true);
    if (m->question) { a.mtmd_input_chunks_free(m->question); m->question = nullptr; }
    m->words.clear();
    m->next = 0;
    m->at = 0;
    m->left = most;
    m->ready = false;
    std::size_t tokens = 0, parts = 0;
    if (m->ears) {
        struct Free { Api &a; mtmd_bitmap *b; ~Free() { if (b) a.mtmd_bitmap_free(b); } } wave{a, sound.empty() ? nullptr : a.mtmd_bitmap_init_from_audio(sound.size(), sound.data())};
        const mtmd_bitmap *all[] = {wave.b};
        const mtmd_input_text t{text.data(), text.size(), false, true};
        m->question = a.mtmd_input_chunks_init();
        if (a.mtmd_tokenize(m->ears, m->question, &t, all, wave.b ? 1 : 0)) fail("вопрос не разобран");
        tokens = a.mtmd_helper_get_n_tokens(m->question);
        parts = a.mtmd_input_chunks_size(m->question);
    } else {
        if (!sound.empty()) fail("эта модель не слушает");
        m->words.resize(text.size() + 8);
        const int n = a.llama_tokenize(a.llama_model_get_vocab(m->model), text.data(), std::int32_t(text.size()), m->words.data(), std::int32_t(m->words.size()), true, true);
        if (n < 0) fail("вопрос не разобран");
        m->words.resize(std::size_t(n));
        // Знак начала есть и в вопросе, и добавлен по правилам модели: нужен один
        if (n > 1 && m->words[0] == m->words[1] && m->words[0] == a.llama_vocab_bos(a.llama_model_get_vocab(m->model))) m->words.erase(m->words.begin());
        tokens = m->words.size();
        parts = (tokens + kBatch - 1) / kBatch;
    }
    if (!parts) fail("пустой вопрос");
    if (tokens + most > std::size_t(m->room)) fail("вопрос длиннее, чем вмещает разговор: " + std::to_string(tokens));
    return std::uint32_t(parts);
}

std::uint32_t Talk::read() {
    Api &a = m->a;
    const std::size_t parts = m->question ? a.mtmd_input_chunks_size(m->question) : (m->words.size() + kBatch - 1) / kBatch;
    if (m->next >= parts) fail("вопрос уже прочитан");
    const bool last = m->next + 1 == parts;
    if (m->question) {
        llama_pos to = m->at;
        if (a.mtmd_helper_eval_chunk_single(m->ears, m->context, a.mtmd_input_chunks_get(m->question, m->next), m->at, 0, kBatch, last, &to)) fail("вопрос не прочитан");
        m->at = to;
    } else {
        const std::size_t from = m->next * kBatch;
        m->feed(m->words.data() + from, std::min<std::size_t>(kBatch, m->words.size() - from), last);
    }
    ++m->next;
    m->ready = last;
    return std::uint32_t(parts - m->next);
}

bool Talk::write(std::uint32_t count, std::string &text) {
    if (!m->ready) fail("вопрос ещё не прочитан");
    Api &a = m->a;
    const auto *vocab = a.llama_model_get_vocab(m->model);
    for (; count; --count) {
        if (asked(m->stop)) fail("остановлено");
        if (!m->left) return false;
        const llama_token t = a.llama_sampler_sample(m->choose, m->context, -1);
        if (a.llama_vocab_is_eog(vocab, t)) { m->left = 0; return false; }
        char piece[512];
        const int n = a.llama_token_to_piece(vocab, t, piece, sizeof piece, 0, false);
        if (n < 0) fail("непонятная метка");
        text.append(piece, std::size_t(n));
        --m->left;
        m->feed(&t, 1, true);
    }
    return true;
}
