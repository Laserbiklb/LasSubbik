#pragma once
// Картинки из файлов для панелей: читаются в стороне, помнятся, пока файл не изменился.
#include "files.h"
#include "project.h"
#include <QHash>
#include <QImage>
#include <QObject>

class SmallPictures : public QObject {
    Q_OBJECT
public:
    explicit SmallPictures(QObject *parent) : QObject(parent) {}
    // Вписанная в side × side точек экрана; пустая — ещё читается или не вышло. Готова — changed
    QImage get(const core::Media &m, int side);
    bool lost(const core::Media &m) const;                     // файла нет или он не читается
    static QImage read(const core::fs::path &file, int side);  // прямо сейчас; из любого потока

signals:
    void changed();

private:
    struct One { QImage image; bool ready = false, busy = false; std::int64_t seen = 0, stamp = 0, size = -1; };
    static QString key(const core::Media &m, int side);
    QHash<QString, One> m_all;
};
