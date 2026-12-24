// Архивы: что записал «Собрать проект», то и читается; испорченный не роняет программу. --big папка — файл больше 4 ГБ.
#include "filetools.h"
#include "unzip.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <string_view>

static int failed = 0, total = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)
using namespace core;
static std::string read(const fs::path &p) { std::string s; readFile(p, s); return s; }

static void big(const fs::path &dir) {
    const fs::path from = dir / "big.bin", zip = dir / "big.zip", to = dir / "out.bin";
    const std::uint64_t size = (std::uint64_t(4) << 30) + 12345;
    { AppendFile f; f.create(from); f.append("start"); f.close(); }
    fs::resize_file(from, size);
    { AppendFile f; CHECK(f.openEnd(from) == Error::None && f.append("finish") == Error::None); }
    const auto t = std::chrono::steady_clock::now();
    ZipWriter z;
    CHECK(z.create(zip) == Error::None && z.add("big.bin", from) == Error::None && z.addData("after.txt", "after") == Error::None && z.finish() == Error::None);
    int seen = 0;
    CHECK(unzip(zip, [&](const std::string &n) { ++seen; return n == "big.bin" ? to : dir / "after.txt"; }, {}) == Error::None);
    CHECK(seen == 2 && fs::file_size(to) == size + 6 && quickPrint(to) == quickPrint(from) && read(dir / "after.txt") == "after");
    std::printf("  файл 4 ГБ туда и обратно: %.1f с\n", std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count());
}

int main(int argc, char **argv) {
    std::system("chcp 65001 >nul");
    const bool large = argc > 2 && std::string_view(argv[1]) == "--big";
    const fs::path dir = (large ? fs::path(argv[2]) : fs::temp_directory_path()) / ("lassubbik-unzip-" + std::to_string(Id::make().a % 1000000));
    fs::create_directories(dir);
    if (large) big(dir);
    else {
        const fs::path zip = dir / "a.zip";
        ZipWriter z;
        const std::string name = "Файлы/клип (2).mp4", body(300000, 'k');
        CHECK(z.create(zip) == Error::None && z.addData(name, body) == Error::None && z.addData("empty", "") == Error::None && z.addData("проект.lsub", "x") == Error::None && z.finish() == Error::None);
        CHECK(unzip(zip, [&](const std::string &n) { return safeName(n) ? dir / "out" / fromUtf8(n) : fs::path(); }, {}) == Error::None);
        CHECK(read(dir / "out" / fromUtf8(name)) == body && read(dir / "out" / fromUtf8("проект.lsub")) == "x" && fs::exists(dir / "out/empty"));
        CHECK(unzip(zip, [](const std::string &) { return fs::path(); }, {}) == Error::NotFound);
        const std::string good = read(zip);
        std::mt19937 g(3);
        int fine = 0;
        for (int i = 0; i < 400; ++i) {
            std::string s = good;
            if (i % 2) s.resize(g() % s.size()); else for (int k = 0; k < 3; ++k) s[s.size() - 1 - g() % 420] = char(g());
            writeFile(zip, s);
            fine += unzip(zip, [&](const std::string &) { return dir / "bad"; }, {}) == Error::None;
        }
        std::printf("  испорчено 400 архивов: ни одного падения, %d открылись\n", fine);
        ++total;
    }
    std::error_code ec;
    fs::remove_all(dir, ec);
    std::printf("Архивы: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
