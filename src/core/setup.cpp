#include "setup.h"
#include "storage.h"
#include <cstring>
#include <fstream>

namespace core {
namespace {
constexpr char kSign[] = "LasSubbik-setup1";                          // 16 знаков
constexpr std::size_t kTail = 16 + 3 * 8;
bool canMake(const fs::path &dir) {
    AppendFile f;
    const fs::path p = dir / "lassubbik-setup.tmp";
    if (f.create(p) != Error::None) return false;
    f.close();
    std::error_code ec;
    fs::remove(p, ec);
    return true;
}
}  // namespace

bool isProgram(const fs::path &dir) {
    std::error_code ec;
    return fs::exists(dir / "Update.exe", ec) && fs::exists(dir / "current" / "LasSubbik2Start.exe", ec);
}

SetupPlace checkSetup(const fs::path &dir, std::uint64_t need, const std::function<std::uint64_t(const fs::path &)> &freeSpace) {
    SetupPlace r;
    const Drive d = driveOf(dir);
    if (d == Drive::Network) return {SetupBad::Network, 0};
    if (d == Drive::Removable) return {SetupBad::Removable, 0};
    if (d != Drive::Fixed || !dir.has_relative_path()) return {SetupBad::NoWrite, 0};
    std::error_code ec;
    if (fs::exists(dir, ec) && !isProgram(dir) && !(fs::is_directory(dir, ec) && fs::is_empty(dir, ec))) return {SetupBad::Foreign, 0};
    fs::path up = dir;                        // папки ещё нет — смотрим ту, в которой она появится
    while (!fs::is_directory(up, ec) && up != up.parent_path()) up = up.parent_path();
    if (freeSpace) r.free = freeSpace(up);
    else if (const auto s = fs::space(up, ec); !ec) r.free = s.available;
    if (r.free < need) r.bad = SetupBad::NoSpace;
    else if (!canMake(up)) r.bad = SetupBad::NoWrite;
    return r;
}

fs::path setupPlace(const fs::path &windows, const fs::path &personal, const fs::path &roomiest, const char *name) {
    if (roomiest.empty() || roomiest.root_name() == windows.root_name()) return personal;
    return ownFolder(roomiest, name);
}

std::string cargoTail(const SetupCargo &c) {
    std::string s(kSign, 16);
    for (const std::uint64_t v : {c.at, c.size, c.need}) for (int i = 0; i < 8; ++i) s += char(v >> (i * 8) & 255);
    return s;
}

std::optional<SetupCargo> findCargo(const fs::path &exe) {
    std::error_code ec;
    const std::uint64_t all = fs::file_size(exe, ec);
    std::ifstream f(exe, std::ios::binary);
    char b[kTail];
    if (ec || all < kTail || !f.seekg(std::streamoff(all - kTail)) || !f.read(b, kTail) || std::memcmp(b, kSign, 16)) return {};
    std::uint64_t v[3]{};
    for (int k = 0; k < 3; ++k) for (int i = 0; i < 8; ++i) v[k] |= std::uint64_t(static_cast<unsigned char>(b[16 + k * 8 + i])) << (i * 8);
    if (!v[1] || v[0] > all || v[1] != all - kTail - v[0]) return {};
    return SetupCargo{v[0], v[1], v[2]};
}

bool takeCargo(const fs::path &exe, const SetupCargo &c, const fs::path &to, const std::function<bool(double)> &progress) {
    std::ifstream in(exe, std::ios::binary);
    std::ofstream out(to, std::ios::binary | std::ios::trunc);
    if (!in.seekg(std::streamoff(c.at)) || !out) return false;
    std::string b(1 << 20, '\0');
    for (std::uint64_t done = 0; done < c.size;) {
        const std::size_t n = std::size_t(std::min<std::uint64_t>(b.size(), c.size - done));
        if (!in.read(b.data(), std::streamsize(n)) || !out.write(b.data(), std::streamsize(n))) return false;
        done += n;
        if (progress && !progress(double(done) / double(c.size))) return false;
    }
    out.close();
    return bool(out);
}

}  // namespace core
