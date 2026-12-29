#include "library.h"
#include "download.h"
#include "home.h"
#include "json.h"
#include "log.h"
#include "sha256.h"
#include "unzip.h"
#include "updates.h"
#include "workspace.h"
#include <chrono>
#include <thread>
#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QFileInfo>
#include <QKeyEvent>
#include <QLocale>
#include <condition_variable>

using namespace theme;
using core::Error;
using core::Fetch;
namespace fs = core::fs;

namespace {
fs::path fp(const QString &s) { return fs::path(QDir::toNativeSeparators(s).toStdWString()); }
QString native(const fs::path &p) { return QString::fromStdWString(p.wstring()); }
QString drive(const fs::path &p) { return native(p).left(2); }
constexpr const char *kPackage = "package.json";

core::RemoteFile hugging(const char *repo, const char *rev, const char *file, quint64 size, const char *sum) {
    const std::string tail = std::string("/") + repo + "/resolve/" + rev + "/" + file;
    return {file, size, sum, {"https://huggingface.co" + tail, "https://hf-mirror.com" + tail}};
}

bool packageReady(const fs::path &dir, const ModelInfo &m) {
    std::string s;
    core::Json j;
    if (core::readFile(dir / kPackage, s) != Error::None || !core::Json::parse(s, j) || j["version"].toString() != m.version()) return false;
    std::error_code ec;
    for (const core::Json &f : j["files"].array())
        if (fs::file_size(dir / core::fromUtf8(f["name"].toString()), ec) != std::uintmax_t(f["size"].toInt()) || ec) return false;
    return !j["files"].array().empty();
}
// Стирается только папка этой модели; ссылка на чужую папку не раскрывается
void removeDir(const fs::path &dir) {
    std::error_code ec;
    if (!dir.empty() && dir.has_filename()) fs::remove_all(dir, ec);
}
}  // namespace

QString sizeText(quint64 n, int digits) {
    const QLocale ru(QLocale::Russian);
    const bool gb = n >= 999500000;
    const double v = double(n) / (gb ? 1e9 : 1e6);
    if (!gb) return tx("size.mb").arg(n ? qMax(1, qRound(v)) : 0);
    QString s = ru.toString(v, 'f', qMax(0, digits - (v < 10 ? 1 : v < 100 ? 2 : 3)));
    while (s.contains(QLatin1Char(',')) && (s.endsWith(QLatin1Char('0')) || s.endsWith(QLatin1Char(',')))) { const bool end = s.endsWith(QLatin1Char(',')); s.chop(1); if (end) break; }
    return tx("size.gb").arg(s);
}

std::string ModelInfo::version() const {
    core::Sha256 h;
    for (const auto &f : files) { const std::string s = f.name + ":" + f.sha256 + "\n"; h.add(s.data(), s.size()); }
    return h.hex();
}

// Размеры и суммы записаны здесь, а не берутся с того же сайта, что и файл. Проверено 23.12.2026.
std::vector<ModelInfo> modelCatalogue() {
    std::vector<ModelInfo> m;
    const auto add = [&](const char *id, const char *section, const char *title, const char *tech, std::vector<core::RemoteFile> files, quint64 shown = 0, const char *warn = nullptr) -> ModelInfo & {
        ModelInfo i{id, section, title, QString::fromLatin1(tech), std::move(files), shown, warn, {}, false};
        if (!i.files.empty()) i.shown = i.size();
        m.push_back(std::move(i));
        return m.back();
    };
    // Без файлов — какая именно сборка пойдёт, решит этап этой нейросети: до него кнопка серая
    const auto asr = [](const char *file, quint64 size, const char *sum) { return hugging("ggml-org/Qwen3-ASR-1.7B-GGUF", "3b2c29585c2180452ccb14d3b6b58127f352400d", file, size, sum); };
    add("qwen3-asr", "models.subs", "model.asr", "Qwen3-ASR",
        {asr("Qwen3-ASR-1.7B-Q8_0.gguf", 2165035232, "cd5f5ce9d7c9c03ff47d54d7f2726e63a39e61e3001640c5d08b6e4d3aed1e6d"),
         asr("mmproj-Qwen3-ASR-1.7B-Q8_0.gguf", 355709376, "24eaf9a96fa94fe36ed0c1de68d44cccdb3f2229ee614e5b1b5bab951bc37883")});
    // В ONNX переведена нами (tools/neuro), поэтому лежит у нас же
    const auto ours = [](const char *file, quint64 size, const char *sum) { return core::RemoteFile{file, size, sum, {std::string("https://github.com/Laserbiklb/LasSubbik/releases/download/neuro-1/aligner-") + file}}; };
    add("aligner-ultra", "models.subs", "model.aligner", "ForcedAligner-Ultra",
        {ours("audio.onnx", 1123621, "7790cc78106094fb9ce65a62e8f3734b88a57bacbc23c620baa825d90a298231"), ours("audio.onnx.data", 632882432, "dfe69b420a7431d0e372995cb5ef8e34868fb8687e3635c7d82f376b5f87a4a7"),
         ours("text.onnx", 3179125, "6cae306f43cb6036fa9e7ce616aea0b2ddc98ae3779d1eb6e54d6e687bf35682"), ours("text.onnx.data", 891215168, "ae5b9223752989a9d106eb81f56a886c3d110806018f4e56ee40b45dddb90454"),
         ours("words.onnx", 311427119, "16964cac5d3bbb665eac5784d06f3e0def34bb2fdc96e8dc79bbf54ae5788911"), ours("head.onnx", 1703192, "a570058cfaacb2860208705d5559878a60d943b7c18096039d53ee3c6b10dca4"),
         ours("tokenizer.json", 11429688, "90934377d8ceace196d3c8f872df96c8b48c6206f019b65e4ac631c04ee18f59")});
    const auto who = [](const char *file, quint64 size, const char *sum) {
        core::RemoteFile f = hugging("Younicorn/pyannote-speaker-diarization-community-1-ONNX", "bc41c4b20a5279ca34ddb2522c3239d6b7fbda7b", file, size, sum);
        f.name = f.name.substr(f.name.rfind('/') + 1);
        return f;
    };
    add("community-1", "models.subs", "model.speakers", "pyannote community-1",
        {who("onnx/segmentation_model.onnx", 5916337, "70e4a62ab8852943bc2308c5249ee0672ef295fb83b881991adf919a563d002d"), who("onnx/embedding_model.onnx", 26548751, "f1c57e3cff42d401b25d4b1f1afd117fc7a11703198a565d97ef37f3ff3b68b1"),
         who("plda_plda.npz", 133852, "9b77bcd840692710dd3496f62ecfeed8d8e5f002fd991b785079b244eab7d255"), who("plda_xvec_transform.npz", 134376, "325f1ce8e48f7e55e9c8aa47e05d2766b7c48c4b25b8de8dd751e7a4cc5fbe8f")});
    const auto ocr = [](const char *repo, const char *rev, const char *folder, quint64 a, const char *as, const char *name = "inference.onnx") {
        core::RemoteFile f = hugging(repo, rev, name, a, as);
        f.name = std::string(folder) + "/" + name;
        return f;
    };
    add("pp-ocrv6", "models.subs", "model.ocr", "PP-OCRv6",
        {ocr("PaddlePaddle/PP-OCRv6_small_det_onnx", "28fe5895c24fd108c19eb3e8479f4ab385fbfc62", "det", 9880512, "d73e0058b7a8086bbd57f3d10b8bcd4ff95363f67e06e2762b5e814fe9c9410e"),
         ocr("PaddlePaddle/PP-OCRv6_small_rec_onnx", "b8f84f0b80c529de40b4fbb3544b84fa7233a513", "rec", 21159378, "5435fd747c9e0efe15a96d0b378d5bd157e9492ed8fd80edf08f30d02fa24634"),
         ocr("PaddlePaddle/PP-OCRv6_small_rec_onnx", "b8f84f0b80c529de40b4fbb3544b84fa7233a513", "rec", 150579, "ab078671bb49f06228eadccd34f1bb501e157f7a047095ffb943ba81512c77d1", "inference.yml")});     // алфавит
    add("hy-mt3-1.8b", "models.translate", "model.mt.fast", "Hy-MT3 1.8B",
        {hugging("tencent/Hy-MT3-1.8B-GGUF", "02969629feae5b30a9c084179517a5de188f8862", "Hy-MT3-1.8B-Q4_K_M.gguf", 1348432160, "bae6e591103654ff43ef0de7d1492f6e6df1f955505f6bb2cc52e86fc399a942")});
    add("hy-mt3-7b", "models.translate", "model.mt.good", "Hy-MT3 7B",
        {hugging("tencent/Hy-MT3-7B-GGUF", "4447cb3fa166b0a9b7219fe942a7fa979ac46423", "Hy-MT3-7B-Q4_K_M.gguf", 5145531232, "e08a5098918c6615e1a84fbe714637237bfdc832e17761bdde4bb65878eb17c9")});
    add("hy-mt3-30b", "models.translate", "model.mt.best", "Hy-MT3 30B-A3B",
        {hugging("tencent/Hy-MT3-30B-A3B-GGUF", "f42e8581c94e4d1b2259d6171fa199a7fae56edd", "Hy-MT3-30B-A3B-Q4_K_M.gguf", 19502694048, "6e301af0e6d374ff16953dd61665c53e2993ef0b439e2d5ee28f1b6f6570bfea")}, 0, "model.need.ram");
    add("lama", "models.clean", "model.fill.fast", "LaMa",
        {hugging("Carve/LaMa-ONNX", "c3c0c9e468934d62e79c329e35d82dd09ff8c444", "lama_fp32.onnx", 208044816, "1faef5301d78db7dda502fe59966957ec4b79dd64e16f03ed96913c7a4eb68d6")});
    // Переведена нами (tools/neuro/propainter.py). Только для бесплатных программ: лицензия S-Lab едет рядом с файлами
    const auto fill = [](const char *file, quint64 size, const char *sum) { return core::RemoteFile{file, size, sum, {std::string("https://github.com/Laserbiklb/LasSubbik/releases/download/neuro-1/propainter-") + file}}; };
    add("propainter", "models.clean", "model.fill.good", "ProPainter",
        {fill("LICENSE.txt", 3688, "3b552fc6319d030531c502950c545449b76394658b73571eafb4739f269116bf"), fill("fill_back.onnx", 3962015, "159b88fd3673498fb2af21068c58ff2f655d73dfdc98cca83bd6bf990d782a0e"),
         fill("fill_fore.onnx", 4256976, "3974dcadcca1b9712d37d87405d1c4ead26402ef95bf6a7965e3a127fe8ad545"), fill("fill_look.onnx", 1346087, "4162168b62b628b58bea6ce5a9c295b440c63d97a6510c656ad871192b09a2ba"),
         fill("fill_show.onnx", 644457, "0e5dd4a8193e8056522f97e627e78455dac391268ea1159a313d6afb1cac271d"), fill("paint_back.onnx", 3401653, "07da56ce333a6107d5c7fe189812e35a4014044dcd7fda2b00c17ef07f7eaafd"),
         fill("paint_draw.bin", 49134208, "ef89b35d03642d3f3ead270d39bab6159e8fc76ac0bc30013204b4f7fe15970b"), fill("paint_draw.onnx", 117784, "163eaf522594e91827c3ff4eb1a6b239ba9165147f513bf6efe1e7691ac3004c"),
         fill("paint_fore.onnx", 3401653, "356a599210f576be61e80302ea4721bb9b986ca369551dcd6627c47bc541fd79"), fill("paint_join.onnx", 890811, "1dc4a6cbe865ba09c36ea3f2b81fd7d4e7cdda57d2fc81050b4b35a451a55124"),
         fill("paint_look.onnx", 8433125, "21a288178ba34bcf3a139e54d2da8bed9226ee6b51fc7cf9b75cea375aa681df"), fill("paint_show.onnx", 7260957, "ba91faa9ecdbe1cf61e90e471690f00d9f556b7d751caaccebe0e382b73088ce"),
         fill("paint_take.onnx", 6424591, "12297e46530c903f3b7bdec9993727462def3de47b597a88a41b550b693fea12"), fill("raft_look.onnx", 8572931, "33afb02743ee2f299b4cef0dc9db818a4d3bce29c48a3b7519c9de35696bdf24"),
         fill("raft_move.onnx", 12744271, "8a71c1ee3fc7fe08e142990bb8a5b29151e9bbd45b19e126ad056162a67b6bc2")});
    const auto best = [](const char *file, quint64 size, const char *sum) {
        core::RemoteFile f = hugging("moonbox-dev/diffuEraser-ONNX", "abfc700bd31476aeca4a38cc00305a717058252d", file, size, sum);
        f.name = f.name.substr(f.name.rfind('/') + 1);
        return f;
    };
    add("diffueraser", "models.clean", "model.fill.best", "DiffuEraser",
        {best("fp16/unet.onnx", 1781285, "8f36ecc2a258be19ce0205d5a52a5ae6eb10e815e98f62f10da64e9fc721e66d"), best("fp16/unet.onnx.data", 2625496320, "5179ab239ca487aab2f3f03eb556e5b918684072b6ac63ce123ca22271ce8d8a"),
         best("fp16/brushnet.onnx", 750288, "b097784e53a9003cc6af87266fbb23004d26c1eb6b1884a9213e50fa20aa3a30"), best("fp16/brushnet.onnx.data", 1772069760, "98ec3773cc7fe5b4a942a4a6a19ac87f8368c851236f3b4fc0b4fd3f94599595"),
         best("fp16/vae_encoder.onnx", 68423492, "58d65b351143aebcb3f46b2aee731dc0efa792a602cbb731fb728f8c417cf15f"), best("fp16/vae_decoder.onnx", 99091326, "4c4e4582fc9c3d1589fdbdfb9d1e7b3a12de38bda8cb780696f9d23b3ef31959"),
         best("fp16/text_embeds.npy", 236672, "5aef4d79fd6bd90ab0baab7e1ee34158f96e6e32fba16ff1aacf6efcb2ccca03"), best("NOTICE.md", 265, "f346a73f91c250ff8b066844e244f6cb653266411020aaea243904c3a9bc111d")}, 0, "model.need.nvidia");
    const auto tam = [](const char *file, quint64 size, const char *sum) { return hugging("jax-image-tools/edgetam-video-onnx", "8ca3d3e4169938e65b552cdf14542fde25e8badb", file, size, sum); };
    add("edgetam", "models.clean", "model.mask", "EdgeTAM",
        {tam("vision_encoder.onnx", 19826101, "57fe1a2b3d500813fe4987c4209b856920f187ab0b7723d81586b607ea2cffc1"), tam("mask_decoder.onnx", 17800677, "ee24ee1cae6ecc71889912c1893e08b09f645bb63875108ccd180f7218a3647d"),
         tam("memory_attention.onnx", 20914958, "6477d775639905945949508c08a2c652d01e5933c0eb00a02225ae5f6aa1602c"), tam("memory_encoder.onnx", 6692568, "035b30f8fb1f7c99211ada6eb9d72f0819de819ef94310b14e8147dc97f120ec")});
    // Только выделение на одном кадре: слежение остаётся за EdgeTAM. Текст лицензии едет рядом с файлами, этого требует SAM License
    const auto sam = [](const char *file, quint64 size, const char *sum) {
        core::RemoteFile f = hugging("onnx-community/sam3-tracker-ONNX", "429305c8a5b3de597243d919a07e4e6bdcd00ef7", file, size, sum);
        f.name = f.name.substr(f.name.rfind('/') + 1);
        return f;
    };
    // Кодировщик переделан нами (tools/neuro/sam3.py): видеопамяти на гигабайт меньше, веса прежние
    const auto eye = [](const char *file, quint64 size, const char *sum) { return core::RemoteFile{file, size, sum, {std::string("https://github.com/Laserbiklb/LasSubbik/releases/download/neuro-1/sam3-") + file}}; };
    add("sam3", "models.clean", "model.mask.best", "SAM 3",
        {eye("LICENSE.txt", 7353, "4dea99bfaa016e21bc860d73f344236bd1e5c4977d1a9a8fd32f822b500ae1be"),
         eye("vision_encoder_fp16.onnx", 1289750, "9740d5b0cb62918b3a249ba55afdb3df14109eed3857c95eaa58be9e1db3ab0f"), sam("onnx/vision_encoder_fp16.onnx_data", 934729728, "4b021a4d3068c9e9153f2f2fcc9e6d280156228671c00ab6c2ddfa737da7f151"),
         sam("onnx/prompt_encoder_mask_decoder_fp16.onnx", 229804, "43241335a89e96cf3e933d31f0af41f2171e4f0ccba62a7d870fa9a5d7c77cc9"), sam("onnx/prompt_encoder_mask_decoder_fp16.onnx_data", 11011072, "3c89f8f56c140806d65c37ec7b25ac70407d52cbfe6d8d0accbc5fff7ead562d")}, 0, "model.need.card");
    add("tapnext", "models.clean", "model.track", "TAPNext++",
        {{"tapnext.onnx", 388864514, "d1d0f10ada85788a3a4a32901c976259696a69ad9d2ac6bb6f7df37b7c447d37", {"https://github.com/Laserbiklb/LasSubbik/releases/download/neuro-1/tapnext.onnx"}}});
    const auto bandit = [](const char *file, quint64 size, const char *sum) { return hugging("rostrumstudios/bandit-v2", "45ebc82c605dd67b730a357ff0917cf1add6e2a6", file, size, sum); };
    add("bandit-v2", "models.sound", "model.voice", "BandIt v2",       // в README — лицензия CC BY-SA 4.0 и авторы: она едет вместе с моделью
        {bandit("bandit_v2_speech.onnx", 80780627, "33a0c717281c33d582a6d958da12c7e50aa2a91281f0e8e525784b236bf509fb"), bandit("README.md", 3350, "33273f896f439e9fa857d6637b26cc6f784c4f3c0921eafd2ac5ba63012f57b3")});
    add("dpdfnet", "models.sound", "model.clean", "DPDFNet",
        {[] { core::RemoteFile f = hugging("Ceva-IP/DPDFNet", "dd6818d00f50c836fed43a6243ebe49116de5964", "onnx/dpdfnet8_48khz_hr.onnx", 14857107, "7b3afbb260a08fe9af3d16e3bda992971be1e7e951d1dee7c2d235f5c43f5631"); f.name = "dpdfnet8_48khz_hr.onnx"; return f; }(),
         hugging("Ceva-IP/DPDFNet", "dd6818d00f50c836fed43a6243ebe49116de5964", "README.md", 4970, "2c4866591f488f690d6997969f313a32c93b107ac1c2dc84984513601f122af3")});
    // Переведены нами (tools/neuro/moss.py, isolator.py); лицензия обеих — Apache-2.0
    const auto clean = [](const char *file, quint64 size, const char *sum) { return core::RemoteFile{file, size, sum, {std::string("https://github.com/Laserbiklb/LasSubbik/releases/download/neuro-1/") + file}}; };
    add("mossformer2", "models.sound", "model.clean.gentle", "MossFormer2", {clean("moss.onnx", 164752726, "978357d137cf168a3002fcd0ba119a0f229e72574b7edf1bb1816baa43ef0ad2")});
    add("voice-isolator", "models.sound", "model.clean.strong", "Voice Isolator 1.5", {clean("isolator-2.onnx", 164533041, "2e17a9c50ce3b31771a333d94a4dce655c7827193a231e3edabdd5a209ad065a")});
    ModelInfo &c = add("cuda", "models.addons", "model.cuda", "CUDA",
        {{"cuda-ep.zip", 306169700, "6cffd87d1c46e2c57c15622b451649429dc95dc8d821b75b6ae7374c19165664", {"https://github.com/microsoft/onnxruntime/releases/download/plugin-ep-cuda/v0.4.0/cuda_ep_cuda12_0.4.0_win-x64.zip"}},
         {"cublas.zip", 391443627, "8c79a9b226de4b3cacfd1f83d24f962d0773be79f1e7b75c6af4ded7e32ae1d6", {"https://github.com/ggml-org/llama.cpp/releases/download/b13733/cudart-llama-bin-win-cuda-12.4-x64.zip"}},
         {"cudnn.zip", 698319054, "69e3b98a4307d9981cdb9503e252a9c7d1d760ded838b5728db98b714ba97088", {"https://files.pythonhosted.org/packages/3e/fe/ed733d2337cdde5af83f6520778c90d5fe6bd5e5cbca16e368e8392ae5f8/nvidia_cudnn_cu12-9.29.0.40-py3-none-win_amd64.whl"}},
         {"cudart.zip", 3591604, "8e018af8fa02363876860388bd10ccb89eb9ab8fb0aa749aaf58430a9f7c4891", {"https://files.pythonhosted.org/packages/59/df/e7c3a360be4f7b93cee39271b792669baeb3846c58a4df6dfcf187a7ffab/nvidia_cuda_runtime_cu12-12.9.79-py3-none-win_amd64.whl"}}});
    c.addon = c.nvidia = true;
    c.about = "model.cuda.about";
    // cudart нужна новая, из пакета NVIDIA: у llama.cpp лежит 12.4, с ней модуль не загружается
    c.take = {"onnxruntime_providers_cuda.dll", "cublas64_12.dll", "cublasLt64_12.dll", "/bin/cudart64_12.dll", "/bin/cudnn64_9.dll", "/bin/cudnn_adv64_9.dll", "/bin/cudnn_cnn64_9.dll",
              "/bin/cudnn_engines_precompiled64_9.dll", "/bin/cudnn_engines_runtime_compiled64_9.dll", "/bin/cudnn_engines_tensor_ir64_9.dll", "/bin/cudnn_ext64_9.dll", "/bin/cudnn_graph64_9.dll",
              "/bin/cudnn_heuristic64_9.dll", "/bin/cudnn_ops64_9.dll", "/licenses/LICENSE", "/licenses/License.txt"};
    ModelInfo &f = add("ffmpeg", "models.addons", "model.ffmpeg", "FFmpeg",
        {{"ffmpeg-9.1-essentials_build.zip", 119467219, "b9bbbb3acece000cbeec994f856649354e52c773807841e78908374b24d658fd",
          {"https://github.com/GyanD/codexffmpeg/releases/download/9.1/ffmpeg-9.1-essentials_build.zip", "https://www.gyan.dev/ffmpeg/builds/packages/ffmpeg-9.1-essentials_build.zip"}}});
    f.addon = true;
    f.take = {"/bin/ffmpeg.exe", "/LICENSE", "/README.txt"};       // GPL: текст лицензии и ссылка на исходники — рядом
    return m;
}

Library::Library(QWidget *window, Settings &settings, Tasks &tasks, const QString &data, std::vector<ModelInfo> models)
    : QObject(window), m_window(window), m_settings(settings), m_tasks(tasks), m_data(fp(data)), m_models(std::move(models)), m_items(m_models.size()), m_pool(new QThreadPool(this)) {
    m_pool->setMaxThreadCount(1);             // дела с диском идут по одному: не обгоняют друг друга
    pickFolder = [this] { return QFileDialog::getExistingDirectory(QApplication::activeWindow() ? QApplication::activeWindow() : m_window, tx("disk.pick")); };
    connect(&tasks, &Tasks::changed, this, &Library::changed);
}
Library::~Library() {
    m_stop.request_stop();
    m_pool->waitForDone();
}

void Library::after(std::function<void()> work, std::function<void()> done) {
    m_pool->start([this, work = std::move(work), done = std::move(done)] {
        work();
        if (done) QMetaObject::invokeMethod(this, done, Qt::QueuedConnection);
    });
}

int Library::find(const std::string &id) const {
    for (size_t i = 0; i < m_models.size(); ++i) if (m_models[i].id == id) return int(i);
    return -1;
}

void Library::ask(const QString &title, const QString &text, const QList<Question::Answer> &a) {
    if (m_question) m_question->close();
    m_question = new Question(QApplication::activeModalWidget() ? QApplication::activeModalWidget() : m_window, title, text, a);
    m_question->ask();
}

// ---------------------------------------------------------------- папки

namespace {
QString keyOf(Library::Place p) { return QLatin1String(p == Library::Models ? "modelsFolder" : "serviceFolder"); }
QString placeText(core::PlaceBad b) {
    using B = core::PlaceBad;
    return b == B::None ? QString() : tx(b == B::Inside ? "place.inside" : b == B::Program ? "place.program" : b == B::Network ? "place.network" : b == B::Removable ? "place.removable" : "place.write");
}
bool samePlace(const fs::path &a, const fs::path &b) { return core::insideOf(a, b) && core::insideOf(b, a); }
}  // namespace
// Пустая настройка — обычное место внутри «Данных»: перенесли их целиком — модели и кэш поехали вместе
fs::path Library::usual(Place p) const {
    const fs::path home = fp(QFileInfo(m_settings.path()).path());
    return p == All ? home : home / core::fromUtf8(p == Models ? core::kHomeModels : core::kHomeCache);
}
fs::path Library::tempFolder() const { return usual(All) / core::fromUtf8(core::kHomeTemp); }
bool Library::apart(Place p) const { return p != All && !m_settings.value(keyOf(p)).toString().isEmpty(); }
QString Library::folder(Place p) const { return apart(p) ? m_settings.value(keyOf(p)).toString() : native(usual(p)); }
void Library::setFolder(Place p, const fs::path &f) { if (samePlace(f, usual(p))) m_settings.remove(keyOf(p)); else m_settings.set(keyOf(p), native(f)); }
fs::path Library::modelDir(const std::string &id) const { return fp(folder(Models)) / core::fromUtf8(id); }

void Library::begin() {
    const QString was = folder(Models);
    m_recovering = true;
    auto gone = std::make_shared<bool>(false);
    const bool made = apart(Models) && m_settings.value(QStringLiteral("modelsMade")).toBool();      // в «Данных» пропасть отдельно не может
    after([this, was, gone, made] {
        core::FolderMove::recover(m_data / "move.log", fp(was));
        std::error_code ec;
        *gone = made && !fs::is_directory(fp(was), ec);
    }, [this, was, gone] {
        m_recovering = false;
        m_gone = *gone;
        if (m_gone && tell) tell(core::MessageKind::Error, tx("models.gone").arg(was), {}, {{tx("disk.choose"), [this] { choose(Models); }, [this] { return m_gone; }}}, true, false, 0);
        emit changed();
        if (!m_gone && !m_counted) refresh();                  // что скачано, нужно знать сразу: окна спрашивают об этом, а помощник берёт дополнение
    });
}

void Library::refresh() {
    if (m_counting) { m_again = true; return; }  // посчитаем ещё раз, когда закончим
    m_counting = true;
    struct All { std::vector<Item> items; quint64 size = 0, free = 0; std::vector<core::CacheItem> projects; QStringList fonts; QHash<QString, quint64> fontSize; fs::path service, models; };
    auto a = std::make_shared<All>();
    a->service = fp(folder(Service));
    a->models = fp(folder(Models));
    after([this, a, stop = m_stop.get_token()] {
        for (const ModelInfo &m : m_models) {
            Item i;
            const fs::path dir = a->models / core::fromUtf8(m.id);
            i.real = core::folderSize(dir, stop);
            a->size += i.real;
            if (!m.files.empty() && packageReady(dir, m)) i.state = State::Ready;
            else {
                std::error_code ec;
                for (const auto &f : m.files) {
                    const fs::path t = dir / core::fromUtf8(f.name);
                    i.have += fs::file_size(t, ec) == f.size && !ec ? f.size : core::partSize(t);
                }
                i.state = i.have ? State::Part : State::Absent;
            }
            a->items.push_back(i);
        }
        a->projects = core::Cache(a->service).list(stop);
        a->free = core::freeSpace(a->service);
        for (const QFileInfo &f : QDir(native(a->models / "Fonts")).entryInfoList(QDir::Files, QDir::Name)) { a->fonts << f.fileName(); a->fontSize[f.fileName()] = quint64(f.size()); }
    }, [this, a] {
        m_items = std::move(a->items);
        m_modelsSize = a->size;
        m_free = a->free;
        m_projects = std::move(a->projects);
        m_fonts = a->fonts;
        m_fontSize = a->fontSize;
        m_counted = true;
        m_counting = false;
        emit changed();
        if (std::exchange(m_again, false)) refresh();
    });
}

void Library::choose(Place p) {
    if (locked()) return;
    const QString picked = pickFolder();
    if (picked.isEmpty()) return;
    const fs::path chosen = fp(picked), now = fp(folder(p)), own = core::ownFolder(chosen, p == Models ? core::kModelsName : core::kCacheName);
    if (p == All) return chooseAll(chosen);
    // Показали на папку программы или на «Данные» — значит, вместе с остальным
    const bool deeper = core::insideOf(chosen, now) && !samePlace(chosen, now);
    if (!deeper && (core::insideOf(chosen, usual(All)) || core::insideOf(chosen, fp(Updates::installed())))) return unite(p);
    auto bad = std::make_shared<core::PlaceBad>();
    auto empty = std::make_shared<bool>(true);
    after([=, this, other = fp(folder(p == Models ? Service : Models)), program = fp(QCoreApplication::applicationDirPath())] {
        *bad = core::checkPlace(chosen, {now, other}, program);
        std::error_code ec;
        *empty = !fs::is_directory(now, ec) || fs::is_empty(now, ec);
    }, [=, this] {
        using B = core::PlaceBad;
        m_problem[p] = placeText(*bad);
        emit changed();
        if (*bad != B::None || locked()) return;
        if (samePlace(own, now) && !m_gone) return;
        if (p == Models && (m_gone || *empty)) {
            setFolder(p, own);                // переносить нечего
            m_settings.set(QStringLiteral("modelsMade"), false);
            m_settings.saveSoon();
            m_gone = false;
            return refresh();
        }
        put(p, own);
    });
}

void Library::put(Place p, const fs::path &own) {
    if (p == Models) return startMove(own);
    // Служебные файлы не переносятся: на новом месте создаются заново, прежние стираются
    const fs::path now = fp(folder(p));
    setFolder(p, own);
    m_settings.saveSoon();
    emit changed();                           // просмотр сразу пишет в новую
    after([now] {
        // Просмотр мог ещё дочитывать кадр оттуда: занятый файл стирается со второго раза. Окно не ждёт
        for (int i = 0; !now.empty() && i < 50 && !core::Cache(now).clearAll(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }, [this] { refresh(); });
}

void Library::unite(Place p) {
    if (locked() || !apart(p)) return;
    m_problem[p].clear();
    if (p == Models && m_gone) {              // прежней папки нет — переносить нечего
        setFolder(p, usual(p));
        m_settings.saveSoon();
        m_gone = false;
        return refresh();
    }
    put(p, usual(p));
}

// До 2.0.3 программа сама заводила обе папки в корне диска, где больше места. Выбранные рукой лежат глубже — их не трогаем
void Library::settle() {
    if (m_settings.value(QStringLiteral("filesTogether")).toBool()) return;
    if (locked()) { connect(this, &Library::changed, this, [this] { settle(); }, Qt::ConnectionType(Qt::SingleShotConnection)); return; }
    m_settings.set(QStringLiteral("filesTogether"), true);
    const auto ours = [this](Place p) { const fs::path f = fp(folder(p)).lexically_normal(); return apart(p) && f.has_parent_path() && f.parent_path() == f.root_path(); };
    if (ours(Service)) put(Service, usual(Service));
    if (!ours(Models) || m_gone) return;
    auto empty = std::make_shared<bool>(true);
    after([empty, now = fp(folder(Models))] { std::error_code ec; *empty = !fs::is_directory(now, ec) || fs::is_empty(now, ec); }, [this, empty] {
        // На диске с программой после переноса должно остаться 10 ГБ — иначе модели лежат, где лежали
        if (!*empty) return startMove(usual(Models), 10000000000ull);
        setFolder(Models, usual(Models));
        refresh();
    });
}

void Library::chooseAll(const fs::path &chosen) {
    const fs::path now = usual(All), root = fp(Updates::installed());
    const fs::path to = !root.empty() && core::insideOf(chosen, root) ? core::homeIn(root) : core::ownFolder(chosen, core::kHomeOut);
    if (samePlace(to, now)) { m_problem[All].clear(); emit changed(); return; }
    struct All_ { core::PlaceBad bad = core::PlaceBad::None; std::uint64_t size = 0, free = 0; fs::path to; };
    auto o = std::make_shared<All_>();
    after([o, to, now, chosen, root] {
        std::error_code ec;
        const bool back = !root.empty() && core::insideOf(to, root);
        o->bad = core::checkPlace(back ? root : chosen, {now}, back ? root / "current" : root);
        o->to = to;
        for (int n = 2; fs::is_directory(o->to, ec) && !fs::is_empty(o->to, ec); ++n) o->to = to.parent_path() / core::fromUtf8(core::toUtf8(to.filename()) + " (" + std::to_string(n) + ")");
        o->size = core::folderSize(now);
        o->free = core::freeSpace(back ? root : chosen);
        if (now.root_path() == to.root_path()) o->free = std::max(o->free, o->size + (2ull << 30));       // тот же диск: файлы не копируются
    }, [this, o] {
        m_problem[All] = placeText(o->bad);
        emit changed();
        if (o->bad != core::PlaceBad::None || locked()) return;
        const std::uint64_t need = o->size + (1ull << 30);
        if (o->free < need) { m_problem[All] = tx("disk.nospace").arg(drive(o->to), sizeText(need), sizeText(o->free)); emit changed(); return; }
        ask(tx("home.ask"), tx("home.ask.text").arg(native(o->to), sizeText(o->size)), {{tx("cancel"), {}}, {tx("home.move"), [this, to = o->to](bool) { if (moveAll && !locked()) moveAll(to); }}});
    });
}

// Новый путь записывает поток окна, перенос ждёт. Программа закрывается — путь остаётся прежним.
bool Library::commitFolder(const fs::path &to, std::stop_token stop) {
    struct Wait { std::mutex m; std::condition_variable_any c; int state = 0; };  // 1 — записано, 2 — не вышло, 3 — не ждём
    auto w = std::make_shared<Wait>();
    QMetaObject::invokeMethod(this, [this, w, to] {
        { std::lock_guard l(w->m); if (w->state == 3) return; }
        const fs::path was = fp(folder(Models));
        setFolder(Models, to);
        m_settings.saveSoon([this, w, was](bool ok) {
            if (!ok) setFolder(Models, was);
            { std::lock_guard l(w->m); if (w->state == 3) { if (ok) setFolder(Models, was); return; } w->state = ok ? 1 : 2; }
            w->c.notify_all();
        });
    }, Qt::QueuedConnection);
    std::unique_lock l(w->m);
    if (!w->c.wait(l, stop, [&] { return w->state != 0; })) w->state = 3;
    return w->state == 1;
}

void Library::startMove(const fs::path &to, std::uint64_t reserve) {
    const fs::path from = fp(folder(Models));
    if (leaving) leaving();
    auto out = std::make_shared<core::FolderMove::Out>();
    QElapsedTimer t;
    t.start();
    TaskSpec s;
    s.kind = "move";
    s.project = false;
    s.text = {tx("move.name"), tx("move.note"), tx("move.stop"), tx("move.stop.text"), tx("move.busy"), tx("move.busy.text")};
    m_moving = true;
    core::FolderMove::Options o = move;
    if (reserve) o.reserve = reserve;
    s.work = [this, from, to, out, o](TaskControl &c) {
        *out = core::FolderMove::run(from, to, m_data / "move.log", [&] { return commitFolder(to, c.stop()); }, o, c.stop(), [&](std::uint64_t a, std::uint64_t b) {
            c.part(b ? double(a) / double(b) : 1);
            c.doing(tx("move.doing").arg(sizeText(a, 2), sizeText(b, 2)));
        });
    };
    s.done = [this, out, t, to](bool) {
        using R = core::FolderMove::Result;
        m_moving = false;
        refresh();
        if (!tell || out->result == R::Stopped) return;
        const MessageAction other{tx("disk.other"), [this] { choose(Models); }, [this] { return !locked(); }};
        if (out->result == R::Done) tell(core::MessageKind::Done, tx("move.done"), native(to), {}, false, false, t.elapsed());
        else if (out->result == R::NoSpace) tell(core::MessageKind::Error, tx("disk.nospace").arg(drive(to), sizeText(out->need), sizeText(out->free)), {}, {other}, false, false, t.elapsed());
        else tell(core::MessageKind::Error, tx("move.failed"), reasonText(out->error, native(to)) + QStringLiteral(" ") + tx("move.stays"), {other}, false, false, t.elapsed());
    };
    m_tasks.start(std::move(s));
}

// ---------------------------------------------------------------- скачать

void Library::whenKnown(std::function<void()> f) {
    if (m_counted && !m_counting && !m_again) return f();
    connect(this, &Library::changed, this, [this, f] { whenKnown(f); }, Qt::ConnectionType(Qt::SingleShotConnection));
    if (!m_counting && !m_again) refresh();
}

void Library::need(const QString &title, const QString &note, const QList<int> &which, const Wanted &w) {
    // Что уже есть, видно только после счёта: он идёт в стороне, прежний мог устареть
    if (!m_counted || m_counting || m_again) {
        connect(this, &Library::changed, this, [=, this] { need(title, note, which, w); }, Qt::ConnectionType(Qt::SingleShotConnection));
        if (!m_counting && !m_again) refresh();
        return;
    }
    QList<int> left;
    QList<QPair<QString, QString>> rows;
    quint64 total = 0;
    for (const int i : which) {
        if (item(i).state == State::Ready) continue;
        const quint64 rest = m_models[size_t(i)].size() - item(i).have;
        left << i;
        if (m_loading.contains(i)) continue;  // уже качается: спрашивать не о чем, действие подождёт
        rows << qMakePair(name(i), sizeText(rest));
        total += rest;
    }
    if (left.isEmpty()) { if (w.run) w.run(); return; }
    if (rows.isEmpty()) { download(left, note, w); return; }
    if (m_ask) m_ask->close();
    auto agreed = std::make_shared<bool>(false);
    m_ask = new DownloadAsk(m_window, title, note, rows, sizeText(total), [=, this] { *agreed = true; download(left, w.brief.isEmpty() ? note : w.brief, w); });
    if (!w.without.isEmpty()) m_ask->no()->setText(w.without);
    if (w.refused) connect(m_ask, &Dialog::closed, this, [agreed, no = w.refused] { if (!*agreed) no(); }, Qt::QueuedConnection);
    m_ask->ask();
    auto paid = std::make_shared<bool>(false);
    after([paid] { *paid = meteredConnection(); }, [this, paid, total, a = m_ask] { if (*paid && a) a->setMetered(tx("download.metered").arg(sizeText(total))); });
}

int Library::download(const QList<int> &asked, const QString &note, const Wanted &w) {
    QList<int> which;
    for (const int i : asked) if (!m_models[size_t(i)].files.empty() && (w.run || !m_loading.contains(i))) which << i;
    if (which.isEmpty() || m_moving || m_recovering) return 0;
    if (m_gone) { choose(Models); return 0; }
    if (folder(Models).isEmpty()) {           // место ещё не выбрано
        connect(this, &Library::changed, this, [=, this] { download(which, note, w); }, Qt::ConnectionType(Qt::SingleShotConnection));
        refresh();
        return 0;
    }
    if (!http) http = std::make_shared<WinHttp>(15000);        // соединение замолчало — пробует заново, а не ждёт полминуты
    m_settings.set(QStringLiteral("modelsMade"), true);
    auto out = std::make_shared<Outcome>();
    QElapsedTimer t;
    t.start();
    const auto same = w.run && mayStart ? mayStart() : std::function<bool()>();
    const bool one = which.size() == 1;
    TaskSpec s;
    s.group = core::TaskGroup::Download;
    s.lane = core::TaskLane::Download;
    s.kind = "download";
    s.project = false;
    s.text.name = one ? tx(m_models[size_t(which[0])].addon ? "download.addon" : "download.one").arg(name(which[0])) : tx("download.many");
    s.text.note = note.isEmpty() ? tx("download.note") : note + QStringLiteral(" ") + tx("download.note");
    s.text.stopTitle = tx("download.stop");
    s.text.stopText = tx("download.stop.text");
    s.text.busyTitle = tx("download.busy");
    s.text.busyText = tx("download.busy.text");
    s.work = [this, which, out, one, net = http, o = fetch, root = fp(folder(Models))](TaskControl &c) {
        quint64 total = 0, before = 0, rest = 0;
        std::error_code ec;
        for (const int i : which) {
            const ModelInfo &m = m_models[size_t(i)];
            total += m.size();
            for (const auto &f : m.files) {
                const fs::path p = root / core::fromUtf8(m.id) / core::fromUtf8(f.name);
                const auto have = fs::file_size(p, ec);
                rest += !ec && have == f.size ? 0 : f.size - std::min<quint64>(f.size, core::partSize(p));
            }
            if (!m.take.empty()) rest += m.size() * 2;  // распакованное
        }
        // Сначала место под всё сразу, а не под первый файл
        const quint64 free = o.freeSpace ? o.freeSpace(root) : core::freeSpace(root);
        out->model = which.first();
        if (free < rest + o.reserve) { out->r = {Fetch::NoSpace, 0, rest + o.reserve, free}; return; }
        fs::create_directories(root, ec);
        std::mutex words;
        quint64 shown = 0;
        for (const int i : which) {
            const ModelInfo &m = m_models[size_t(i)];
            const fs::path dir = root / core::fromUtf8(m.id);
            out->model = i;
            if (packageReady(dir, m)) { before += m.size(); continue; }
            core::Json::Array list;
            for (const auto &f : m.files) {
                const fs::path target = dir / core::fromUtf8(f.name);
                out->begun = true;
                std::string sum;
                // Докачан раньше, а программа закрылась до конца всей модели
                const bool there = fs::file_size(target, ec) == f.size && !ec && core::sha256File(target, sum, [&](std::uint64_t) { return !c.stopped(); }) == Error::None && sum == f.sha256;
                if (!there) out->r = core::fetchFile(*net, f, target, o, c.stop(), [&](std::uint64_t have, bool checking) {
                    const quint64 all = before + (checking ? f.size : have);
                    c.part(qMin(.9999, double(all) / double(total)));
                    std::lock_guard l(words);
                    if (all / 1000000 == shown && !checking) return;  // надпись меняется не чаще раза на мегабайт
                    shown = all / 1000000;
                    const QString sizes = tx("download.of").arg(sizeText(all, all < 10000000000 ? 2 : 3), sizeText(total, total < 10000000000 ? 2 : 3));
                    c.doing(checking ? tx("download.check") : one ? sizes : tx("download.doing").arg(name(i), sizes));
                });
                if (c.stopped() || out->r.what != Fetch::Done) return;
                before += f.size;
                if (m.take.empty()) list.push_back(core::Json::Object{{"name", f.name}, {"size", std::int64_t(f.size)}});
            }
            if (!m.take.empty()) {
                c.doing(tx("download.unpack"));
                std::vector<fs::path> got;
                for (const auto &f : m.files) if (out->disk == Error::None && !c.stopped()) out->disk = unzip(dir / core::fromUtf8(f.name), [&](const std::string &n) {
                    for (const std::string &t : m.take) if (n.ends_with(t)) { got.push_back(dir / core::fromUtf8(t.substr(t.rfind('/') + 1))); return got.back(); }
                    return fs::path();
                }, c.stop());
                if (c.stopped()) return;
                if (out->disk != Error::None) { out->r.what = out->disk == Error::NoSpace ? Fetch::NoSpace : Fetch::Disk; out->r.need = m.size() * 2 + o.reserve; out->r.free = core::freeSpace(dir); return; }
                for (const fs::path &p : got) list.push_back(core::Json::Object{{"name", core::toUtf8(p.filename())}, {"size", std::int64_t(fs::file_size(p, ec))}});
                for (const auto &f : m.files) fs::remove(dir / core::fromUtf8(f.name), ec);
            }
            // Запись «готово» — последней: до неё модель считается недокачанной
            if (out->disk = core::writeFile(dir / kPackage, core::Json(core::Json::Object{{"version", m.version()}, {"files", std::move(list)}}).dump()); out->disk != Error::None) { out->r.what = Fetch::Disk; return; }
        }
        c.part(1);
    };
    auto self = std::make_shared<int>(0);
    s.done = [this, which, out, note, w, same, t, self](bool stopped) {
        for (const int i : which) m_loading.remove(i, *self);
        refresh();
        if (!stopped) downloaded(which, *out, note, w, same, t.elapsed());
    };
    const int id = *self = m_tasks.start(std::move(s));
    for (const int i : which) m_loading.insert(i, id);
    emit changed();
    return id;
}

void Library::downloaded(const QList<int> &which, const Outcome &o, const QString &note, const Wanted &w, const std::function<bool()> &same, qint64 ms) {
    if (!tell) return;
    const MessageAction again{tx("download.again"), [=, this] { download(which, note, w); }, [this, i = which.first()] { return item(i).state != State::Ready && !m_loading.contains(i); }};
    const QString bad = name(o.model);
    switch (o.r.what) {
    case Fetch::Done: {
        QStringList names;
        for (const int i : which) names << name(i);
        if (w.run && same && same()) { if (o.begun) tell(core::MessageKind::Done, tx("download.done").arg(names.join(QStringLiteral(", "))), {}, {}, false, true, ms); return w.run(); }
        QList<MessageAction> a;
        if (w.run) a << MessageAction{w.button, w.run, {}};
        tell(core::MessageKind::Done, tx("download.done").arg(names.join(QStringLiteral(", "))), {}, a, false, true, ms);
        return;
    }
    case Fetch::NoSpace: {
        QList<MessageAction> a{{tx("disk.other"), [this] { choose(Models); }, [this] { return !locked(); }}};
        if (o.begun) a << again;
        return tell(core::MessageKind::Error, tx("disk.nospace").arg(drive(fp(folder(Models))), sizeText(o.r.need), sizeText(o.r.free)), {}, a, false, true, ms);
    }
    case Fetch::Offline: return tell(core::MessageKind::Error, tx("download.offline").arg(bad), {}, {again}, false, true, ms);
    case Fetch::Refused: return tell(core::MessageKind::Error, tx("download.refused").arg(bad).arg(o.r.code), {}, {again}, false, true, ms);
    case Fetch::BadSum: return tell(core::MessageKind::Error, tx("download.badsum").arg(bad), {}, {again}, false, true, ms);
    case Fetch::Disk: return tell(core::MessageKind::Error, tx("download.disk").arg(bad), reasonText(o.disk == Error::None ? Error::Io : o.disk, folder(Models)), {again}, false, true, ms);
    case Fetch::Stopped: return;
    }
}

void Library::askRemove(int i) {
    const Item it = item(i);
    ask(tx("model.remove").arg(name(i), sizeText(it.real)), tx(m_models[size_t(i)].nvidia ? "addon.remove.text" : "model.remove.text"), {{tx("cancel"), {}}, {tx("model.delete"), [this, i](bool) {
        if (m_loading.contains(i) || m_moving) return;
        if (leaving) leaving();
        after([dir = modelDir(m_models[size_t(i)].id)] {
            // Помощник нейросетей только что закрылся и ещё отпускает файлы
            for (int n = 0; n < 30 && (removeDir(dir), fs::exists(dir)); ++n) std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }, [this] { refresh(); });
    }}});
}

// ---------------------------------------------------------------- место на диске

int Library::limitGb() const { return qMax(kLimitMin, m_settings.value(QStringLiteral("serviceLimit")).toInt(kLimit)); }
void Library::setLimitGb(int gb) {
    m_settings.set(QStringLiteral("serviceLimit"), qBound(kLimitMin, gb, 100000));
    projectOpened(m_open, {});
    emit changed();
}

core::fs::path Library::serviceFolder() const { return fp(folder(Service)); }

void Library::projectOpened(const std::string &key, const std::string &name) {
    m_open = key;
    const fs::path f = fp(folder(Service));
    if (f.empty()) return;
    after([f, key, name, limit = quint64(limitGb()) * 1000000000] {
        const core::Cache c(f);
        if (!name.empty()) c.opened(key, name, core::nowMs());
        std::error_code ec;
        if (const int n = fs::is_directory(f, ec) ? c.trim(limit, key, 10000000000ull) : 0) core::note("service.trim", {{"projects", n}});
    }, [this] { if (m_counted) refresh(); });
}

void Library::clearProject(const std::string &key) { after([f = fp(folder(Service)), key] { core::Cache(f).clear(key); }, [this] { refresh(); }); }
void Library::clearProjects() { after([f = fp(folder(Service))] { core::Cache(f).clearAll(); }, [this] { refresh(); }); }

void Library::askFonts() {
    // По строке на шрифт; файл, который не читается как шрифт, — своим именем
    QList<FontSet> all = fontSets ? fontSets() : QList<FontSet>();
    QStringList rest = m_fonts;
    for (const FontSet &s : all) for (const QString &f : s.files) rest.removeAll(f);
    for (const QString &f : rest) if (!f.endsWith(QStringLiteral(".part"))) all << FontSet{f, {f}, false};
    QStringList lines, files;
    int n = 0, kept = 0;
    quint64 size = 0;
    for (const FontSet &s : all) {
        quint64 its = 0;
        for (const QString &f : s.files) its += m_fontSize.value(f);
        lines << (s.used ? tx("fonts.used").arg(s.name) : s.name + u' ' + sizeText(its));
        if (s.used) { ++kept; continue; }
        ++n;
        size += its;
        files << s.files;
    }
    if (lines.size() > 12) { const auto more = lines.size() - 12; lines = lines.mid(0, 12); lines << tx("fonts.more").arg(more); }
    if (!n) return ask(tx("disk.fonts").remove(u'…'), tx("fonts.none.free"), {{tx("ok"), {}}});
    if (kept) lines << QString() << tx("fonts.kept");
    for (const QString &f : rest) if (f.endsWith(QStringLiteral(".part"))) files << f;
    const char *const title = n % 10 == 1 && n % 100 != 11 ? "fonts.remove.one" : n % 10 >= 2 && n % 10 <= 4 && (n % 100 < 12 || n % 100 > 14) ? "fonts.remove.few" : "fonts.remove.many";
    ask(tx(title).arg(n).arg(sizeText(size)), lines.join(QLatin1Char('\n')), {{tx("cancel"), {}}, {tx("model.delete"), [this, files](bool) {
        if (locked()) return;
        const auto busy = std::make_shared<QStringList>();
        after([dir = fp(folder(Models)) / "Fonts", files, busy] {
            std::error_code ec;
            for (const QString &f : files) if (!fs::remove(dir / fp(f), ec) && ec) *busy << f;
            fs::remove_all(dir / ".load", ec);                 // недокачанное
            fs::remove(dir, ec);
        }, [this, busy] {
            if (!busy->isEmpty() && tell) tell(core::MessageKind::Error, tx("fonts.busy").arg(busy->join(QStringLiteral(", "))), {}, {}, false, false, 0);
            refresh();
        });
    }}});
}

void Library::askEverything() {
    quint64 n = m_modelsSize;
    for (const auto &p : m_projects) n += p.size;
    ask(tx("disk.everything.ask").arg(sizeText(n)), tx("disk.everything.text"), {{tx("cancel"), {}}, {tx("model.delete"), [this](bool) {
        if (locked()) return;
        after([this, service = fp(folder(Service)), models = fp(folder(Models))] {
            core::Cache(service).clearAll();
            for (const ModelInfo &m : m_models) removeDir(models / core::fromUtf8(m.id));
        }, [this] { refresh(); });
    }}});
}

// ---------------------------------------------------------------- DownloadAsk

DownloadAsk::DownloadAsk(QWidget *owner, const QString &title, const QString &note, const QList<QPair<QString, QString>> &rows, const QString &total, std::function<void()> yes)
    : Dialog(owner, title, 440), m_run(std::move(yes)) {
    for (const auto &[n, s] : rows) {
        m_names << new Label(n, 13, 400, 0xffd2d2d2, this);
        m_names.last()->setElide(true);
        m_sizes << new Label(s, 13, 400, kGray, this);
        m_sizes.last()->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    }
    m_note = new Label(note, 13, 400, kGray, this);
    m_note->setWrap(1.5);
    m_no = new Button(Button::Normal, tx("cancel"), {}, this);
    m_no->setFill(QColor(0x3d, 0x3d, 0x3d));
    m_no->setPadding(11, 11);
    m_yes = new Button(Button::Primary, tx("download.yes").arg(total), {}, this);
    m_yes->setFontSize(13, 600);
    connect(m_no, &QAbstractButton::clicked, this, &QWidget::close);
    connect(m_yes, &QAbstractButton::clicked, this, [this] { const auto run = std::exchange(m_run, {}); close(); if (run) run(); });
    arrange();
}

void DownloadAsk::arrange() {
    const QRect b = body();
    const int x = b.left() + 20, w = b.width() - 40;
    int y = b.top() + kHeader + 4 + 4;
    for (int i = 0; i < m_names.size(); ++i, y += 34) {
        m_names[i]->setGeometry(x + 14, y, w - 28 - 90, 34);
        m_sizes[i]->setGeometry(x + w - 14 - 90, y, 90, 34);
    }
    y += 4;
    for (Label *l : {m_note, m_metered}) {
        if (!l || l->text().isEmpty()) continue;
        const int h = l->heightForWidth(w);
        l->setGeometry(x, y + 12, w, h);
        y += 12 + h;
    }
    y += 18;
    m_yes->setGeometry(x + w - m_yes->sizeHint().width(), y, m_yes->sizeHint().width(), 28);
    m_no->setGeometry(m_yes->x() - 8 - m_no->sizeHint().width(), y, m_no->sizeHint().width(), 28);
    setBodyHeight(y + 28 + 18 - b.top());
}

void DownloadAsk::setMetered(const QString &line) {
    m_metered = new Label(line, 13, 400, 0xffd9a25c, this);
    m_metered->setWrap(1.5);
    m_metered->show();
    arrange();
}
void DownloadAsk::ask() {
    const QSize o = parentWidget()->size(), b = body().size();
    openAt({(o.width() - b.width()) / 2, qBound(0, qRound(o.height() * 270 / 768.), qMax(0, o.height() - b.height()))}, true, true);
}
void DownloadAsk::paintEvent(QPaintEvent *e) {
    Dialog::paintEvent(e);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r(body().left() + 20, body().top() + kHeader + 4, body().width() - 40, 8 + 34. * m_names.size());
    round(p, r, 8, QColor(0x30, 0x30, 0x30));
    for (int i = 1; i < m_names.size(); ++i) p.fillRect(QRectF(r.left() + 14, r.top() + 4 + 34 * i, r.width() - 28, 1), QColor(0x3f, 0x3f, 0x3f));
}
void DownloadAsk::keyPressEvent(QKeyEvent *e) {
    if (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) (focusWidget() == m_no ? m_no : m_yes)->click();
    else Dialog::keyPressEvent(e);
}
