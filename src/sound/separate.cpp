#include "separate.h"
#include "files.h"
#include "flac.h"
#include <algorithm>
#include <cmath>

namespace sound {
namespace fs = std::filesystem;
namespace {
constexpr int kPart = 65536;
constexpr double kFull = 8388608;                  // 24 бита
constexpr double kCount = .97;                     // остальное — запись готовых файлов
std::int64_t level(float v) { return std::clamp<std::int64_t>(std::llround(double(v) * kFull), -8388608, 8388607); }
Baked of(core::Error e) { return e == core::Error::NoSpace ? Baked::NoSpace : Baked::Failed; }
}  // namespace

Separated separate(const core::SplitJob &job, const fs::path &folder, const VoiceOf &voice, std::stop_token stop, const EditStore::Progress &progress, const std::function<void()> &make) {
    Separated r;
    const std::int64_t length = job.part.to - job.part.from;
    const EditRead source = readEdits(job.media, job.base, job.channels, job.stream, stop);
    if (!source || length <= 0) { r.result = Baked::NoSource; return r; }
    const SplitRead read = [&](std::int64_t from, float *out, int count) { return source(job.part.from + from, out, count); };
    std::error_code ec;
    if (make) make();
    fs::create_directories(folder, ec);
    // Черновик голоса и два готовых файла
    if (const auto space = fs::space(folder, ec); !ec && space.available < std::uintmax_t(length) * 24 + (64u << 20)) { r.result = Baked::NoSpace; return r; }
    const std::string id = core::Id::make().text();
    const fs::path draft = folder / core::fromUtf8(id + ".part"), voicePart = folder / core::fromUtf8(id + "-1.part"), backPart = folder / core::fromUtf8(id + "-2.part");
    struct Drop {
        std::vector<fs::path> all;
        ~Drop() { std::error_code no; for (const fs::path &f : all) fs::remove(f, no); }
    } drop{{draft, voicePart, backPart}};
    std::shared_ptr<WavFile> found;
    std::vector<float> x(std::size_t(kPart) * 2), v(x.size());
    {
        WavWriter w;
        if (const core::Error e = w.create(draft, 48000, 2); e != core::Error::None) { r.result = of(e); return r; }
        core::Error bad = core::Error::None;
        const bool whole = voice(length, read, [&](const float *s, int n) { bad = w.add(s, n); return bad == core::Error::None && !stop.stop_requested(); }, [&](double p) { if (progress) progress(p * kCount); });
        if (bad == core::Error::None) bad = w.close(); else w.close();
        if (bad != core::Error::None) { r.result = of(bad); return r; }
        if (!whole || stop.stop_requested()) { r.result = Baked::Stopped; return r; }
        found = WavFile::open(draft);
        if (!found || found->frames() != length) return r;
    }
    // Громче 0 дБ — в 24 бита не помещается
    for (std::int64_t at = 0; at < length && !r.wide; at += kPart) {
        const int n = int(std::min<std::int64_t>(kPart, length - at));
        if (stop.stop_requested() || !read(at, x.data(), n)) { r.result = Baked::Stopped; return r; }
        if (!found->read(at, v.data(), n)) return r;
        for (std::size_t i = 0; i < std::size_t(n) * 2; ++i) r.wide = r.wide || std::abs(x[i]) > 1 || std::abs(v[i]) > 1 || std::abs(x[i] - v[i]) > 1;
    }
    if (progress) progress(kCount + (1 - kCount) / 3);
    const auto backOf = [&](std::int64_t from, float *out, int n) {
        for (int done = 0; done < n;) {
            const int k = std::min(n - done, kPart);
            if (!read(from + done, x.data(), k) || !found->read(from + done, v.data(), k)) return false;
            for (std::size_t i = 0; i < std::size_t(k) * 2; ++i) out[std::size_t(done) * 2 + i] = r.wide ? x[i] - v[i] : float(double(level(x[i]) - level(v[i])) / kFull);
            done += k;
        }
        return true;
    };
    const auto wav = [&](const fs::path &to, const SplitRead &from) {
        WavWriter w;
        core::Error e = w.create(to, 48000, 2);
        std::vector<float> s(std::size_t(kPart) * 2);
        for (std::int64_t at = 0; at < length && e == core::Error::None; at += kPart) {
            const int n = int(std::min<std::int64_t>(kPart, length - at));
            if (stop.stop_requested() || !from(at, s.data(), n)) return Baked::Stopped;
            e = w.add(s.data(), n);
        }
        if (e == core::Error::None) e = w.close();
        return e == core::Error::None ? Baked::Done : of(e);
    };
    const auto save = [&](const fs::path &to, const SplitRead &from) {
        if (r.wide) return wav(to, from);
        if (media::flacFile(to, length, from, stop)) return Baked::Done;
        if (stop.stop_requested()) return Baked::Stopped;
        const auto space = fs::space(folder, ec);
        return !ec && space.available < (16u << 20) ? Baked::NoSpace : Baked::Failed;
    };
    const char *end = r.wide ? ".wav" : ".flac";
    if ((r.result = save(voicePart, [&](std::int64_t from, float *out, int n) { return found->read(from, out, n); })) != Baked::Done) return r;
    if (progress) progress(kCount + (1 - kCount) * 2 / 3);
    if ((r.result = save(backPart, backOf)) != Baked::Done) return r;
    const std::string names[2] = {id + " голос" + end, id + " фон" + end};
    const fs::path ready = folder / core::fromUtf8(names[0]);
    if (const core::Error e = core::replaceFile(voicePart, ready); e != core::Error::None) { r.result = of(e); return r; }
    if (const core::Error e = core::replaceFile(backPart, folder / core::fromUtf8(names[1])); e != core::Error::None) { fs::remove(ready, ec); r.result = of(e); return r; }
    found.reset();
    r.files = {core::splitFolder() + names[1], core::splitFolder() + names[0]};
    if (progress) progress(1);
    return r;
}

MovedOut moveOut(const core::SplitFiles &files, const fs::path &source, const fs::path &spare, const std::string &voice, const std::string &back) {
    const fs::path from[2] = {core::realPath(files.voice), core::realPath(files.back)};
    const std::string names[2] = {voice, back};
    for (const fs::path &folder : {source.parent_path(), spare}) {
        if (folder.empty()) continue;
        std::error_code ec;
        fs::create_directories(folder, ec);
        fs::path to[2];
        bool good = true;
        for (std::size_t i = 0; i < 2 && good; ++i) {
            const std::string stem = core::toUtf8(source.stem()) + " — " + names[i], end = core::toUtf8(from[i].extension());
            to[i] = folder / core::fromUtf8(stem + end);
            for (int n = 2; fs::exists(to[i], ec); ++n) to[i] = folder / core::fromUtf8(stem + " (" + std::to_string(n) + ")" + end);
            // Сначала копия: на другом диске переименовать нельзя, а прежний файл остаётся, пока не готовы оба
            good = fs::copy_file(from[i], to[i], ec) && !ec;
        }
        if (good) { for (const fs::path &f : from) fs::remove(f, ec); return {to[0], to[1]}; }
        for (const fs::path &f : to) if (!f.empty()) fs::remove(f, ec);
    }
    return {};
}

}  // namespace sound
