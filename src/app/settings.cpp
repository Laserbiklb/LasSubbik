#include "settings.h"
#include "identity.h"
#include "secret.h"
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QSaveFile>
#include <QThread>
#include <windows.h>

// Запускающий файл уже перевёз всё на место; пока программа открыта, оно не меняется
const core::Home &programHome() {
    static const core::Home h = [] {
        wchar_t b[32768];
        GetModuleFileNameW(nullptr, b, DWORD(std::size(b)));
        return core::findHome(core::homeWays(b, LAS_WIDE(LAS_ID), LAS_WIDE(LAS_NAME)));
    }();
    return h;
}

QString Settings::defaultFolder() {
    return QDir::fromNativeSeparators(QString::fromStdWString(programHome().settings.wstring()));
}

QString Settings::path() const { return m_folder + QStringLiteral("/settings.json"); }
QString Settings::copyPath() const { return m_folder + QStringLiteral("/settings.copy.json"); }

bool Settings::read(const QString &file, QJsonObject &out, bool &exists) const {
    QFile f(file);
    exists = f.exists();
    if (!exists) return false;
    // Файл на миг бывает занят антивирусом: сдаться сразу — значит потерять настройки
    for (int i = 0; i < 10 && !f.open(QIODevice::ReadOnly); ++i) QThread::msleep(30);
    if (!f.isOpen()) { qWarning("Файл настроек занят: %s", qPrintable(f.errorString())); return false; }
    QJsonParseError e{};
    const auto d = QJsonDocument::fromJson(f.readAll(), &e);
    if (!d.isObject()) { qWarning("Файл настроек испорчен: %s", qPrintable(e.errorString())); return false; }
    out = d.object();
    return true;
}

Settings::Settings(const QString &folder) : m_folder(folder) {
    bool exists = false, copy = false;
    if (read(path(), m_data, exists)) m_start = Read;
    else if (exists) {
        // Испорченный остаётся рядом для разбора
        QFile::remove(path() + QStringLiteral(".bad"));
        QFile::rename(path(), path() + QStringLiteral(".bad"));
        m_start = read(copyPath(), m_data, copy) ? FromCopy : Broken;
        m_change = m_start == FromCopy;
    } else if (read(copyPath(), m_data, copy)) { m_start = FromCopy; m_change = true; }        // файла нет, а запасной цел
    m_timer.setSingleShot(true);
    m_timer.setInterval(500);
    connect(&m_timer, &QTimer::timeout, this, [this] { saveSoon(); });
    if (dirty()) save();
    m_thread = std::jthread([this](std::stop_token s) { run(s); });
}

Settings::~Settings() { save(); }

void Settings::touch(const QString &key) {
    ++m_change;
    m_timer.start();
    emit changed(key);
}

void Settings::set(const QString &key, const QJsonValue &v) {
    if (m_data.contains(key) && m_data.value(key) == v) return;
    m_data.insert(key, v);
    touch(key);
}

void Settings::remove(const QString &key) {
    if (!m_data.contains(key)) return;
    m_data.remove(key);
    touch(key);
}

bool Settings::save() {
    m_timer.stop();
    return !dirty() || write(m_data, m_change);
}

void Settings::saveSoon(std::function<void(bool)> done) {
    m_timer.stop();
    {
        std::lock_guard g(m_lock);
        m_next = m_data;
        m_nextChange = m_change;
        m_has = true;
        if (done) m_done.push_back(std::move(done));
    }
    m_wake.notify_one();
}

void Settings::run(std::stop_token stop) {
    for (;;) {
        QJsonObject data;
        int change;
        std::vector<std::function<void(bool)>> done;
        {
            std::unique_lock g(m_lock);
            if (!m_wake.wait(g, stop, [&] { return m_has; })) return;
            data = std::exchange(m_next, {});
            change = m_nextChange;
            done.swap(m_done);
            m_has = false;
        }
        const bool ok = write(data, change);
        if (!done.empty()) QMetaObject::invokeMethod(this, [done = std::move(done), ok] { for (const auto &f : done) f(ok); }, Qt::QueuedConnection);
    }
}

bool Settings::write(const QJsonObject &all, int change) {
    std::lock_guard g(m_disk);
    if (change <= m_written) return true;  // более новое уже на диске
    if (onWrite) onWrite();
    QDir().mkpath(m_folder);
    const QByteArray data = QJsonDocument(all).toJson();
    const auto write = [&](const QString &p) {
        QSaveFile f(p);  // сначала рядом, потом замена: сбой не испортит прежний файл
        return f.open(QIODevice::WriteOnly) && f.write(data) == data.size() && f.commit();
    };
    if (!write(path())) return false;
    m_written = change;
    write(copyPath());
    return true;
}

QString Settings::secret(const QString &service) const {
    std::string plain;
    const auto sealed = m_data.value(QLatin1String(core::kSecretsField)).toObject().value(service).toString().toStdString();
    return core::openSecret(sealed, plain) ? QString::fromStdString(plain) : QString();
}

bool Settings::setSecret(const QString &service, const QString &key) {
    if (secret(service) == key) return true;
    QJsonObject all = m_data.value(QLatin1String(core::kSecretsField)).toObject();
    if (key.isEmpty()) all.remove(service);
    else {
        const std::string sealed = core::sealSecret(key.toStdString());
        if (sealed.empty()) return false;
        all.insert(service, QString::fromStdString(sealed));
    }
    set(QLatin1String(core::kSecretsField), all);
    return true;
}
