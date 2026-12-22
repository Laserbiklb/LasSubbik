#include "settings.h"
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QSaveFile>
#include <QStandardPaths>

QString Settings::defaultFolder() {
    return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation).isEmpty()
        ? QDir::homePath() : qEnvironmentVariable("APPDATA") + QStringLiteral("/LasSubbik 2");
}

QString Settings::path() const { return m_folder + QStringLiteral("/settings.json"); }

Settings::Settings(const QString &folder) : m_folder(folder) {
    QFile f(path());
    if (f.open(QIODevice::ReadOnly)) {
        QJsonParseError e{};
        const auto d = QJsonDocument::fromJson(f.readAll(), &e);
        f.close();
        if (d.isObject()) m_data = d.object();
        else {
            // Файл испорчен: откладываем его в сторону и начинаем с обычных настроек
            qWarning("Файл настроек испорчен: %s", qPrintable(e.errorString()));
            QFile::remove(path() + QStringLiteral(".bad"));
            QFile::rename(path(), path() + QStringLiteral(".bad"));
        }
    }
    m_timer.setSingleShot(true);
    m_timer.setInterval(500);
    connect(&m_timer, &QTimer::timeout, this, [this] { save(); });
}

Settings::~Settings() { save(); }

void Settings::set(const QString &key, const QJsonValue &v) {
    if (m_data.value(key) == v) return;
    m_data.insert(key, v);
    m_dirty = true;
    m_timer.start();
}

bool Settings::save() {
    m_timer.stop();
    if (!m_dirty) return true;
    QDir().mkpath(m_folder);
    QSaveFile f(path());  // сначала рядом, потом замена: сбой не испортит прежний файл
    if (!f.open(QIODevice::WriteOnly)) return false;
    f.write(QJsonDocument(m_data).toJson());
    if (!f.commit()) return false;
    m_dirty = false;
    return true;
}
