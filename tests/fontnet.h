#pragma once
// Поддельный каталог шрифтов: сеть не нужна, а шрифты — Inter под другим именем.
#include "download.h"
#include "sha256.h"
#include <QFile>
#include <QStringList>
#include <atomic>
#include <thread>

struct FontNet : core::Http {
    std::map<std::string, std::string> files;
    std::atomic<int> calls{0}, slow{0};
    Reply get(const std::string &url, std::uint64_t from, std::uint64_t to, const std::function<bool(const Reply &)> &head, const Sink &sink, std::stop_token stop) override {
        ++calls;
        const auto f = files.find(url);
        if (f == files.end()) { const Reply r{404}; head(r); return r; }
        Reply r{206, f->second.size()};
        if (!head(r)) return r;
        for (std::uint64_t at = from; at < to; at += 16384) {
            if (stop.stop_requested()) { r.cut = true; return r; }
            if (slow) std::this_thread::sleep_for(std::chrono::milliseconds(slow));
            if (!sink(f->second.data() + at, std::size_t(std::min<std::uint64_t>(16384, to - at)))) return r;
        }
        return r;
    }
};

// Имя из пяти букв — на место «Inter» в таблице имён
inline QByteArray fontNamed(const char *name) {
    QFile src(QStringLiteral(LAS_SOURCE) + "/res/fonts/Inter-Regular.ttf");
    if (!src.open(QIODevice::ReadOnly)) return {};
    QByteArray b = src.readAll(), a, to;
    for (const char c : std::string("Inter")) { a += '\0'; a += c; }
    for (const char c : std::string(name)) { to += '\0'; to += c; }
    return b.replace(a, to);
}
// Строка каталога. works — сервер его отдаёт (с запасного адреса), honest — отдаёт то, что обещано
inline QString fontOffer(FontNet &net, const char *name, int group, bool works = true, bool honest = true) {
    const QByteArray b = fontNamed(name);
    core::Sha256 h;
    h.add(b.data(), std::size_t(b.size()));
    const std::string n = name, path = "ofl/" + n + "/" + n + "[wght].ttf";
    if (works) net.files["https://cdn.jsdelivr.net/gh/google/fonts@abc/ofl/" + n + "/" + n + "%5Bwght%5D.ttf"] = honest ? b.toStdString() : std::string(std::size_t(b.size()), 'x');
    return QStringLiteral("{\"name\":\"%1\",\"group\":%2,\"faces\":1,\"size\":%3,\"files\":[{\"path\":\"%4\",\"size\":%3,\"sha256\":\"%5\"}]}").arg(name).arg(group).arg(b.size()).arg(QString::fromStdString(path), QString::fromStdString(h.hex()));
}
inline QByteArray fontCatalog(const QStringList &rows) { return "{\"commit\":\"abc\",\"fonts\":[" + rows.join(u',').toUtf8() + "]}"; }
