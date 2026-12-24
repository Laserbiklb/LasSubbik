#pragma once
// Добавление файлов: что это за файл, чем он стал на таймлайне и почему не добавился. Файлы читаются в стороне.
#include "sequence.h"
#include "reader.h"
#include <QObject>
#include <QStringList>
#include <QWidget>
#include <functional>

namespace fileimport {

enum class Kind { Video, Audio, Image, Subs, Project, Other };
Kind kindOf(const QString &path);              // по расширению — для слов, пока файл держат над окном
QString filter();                              // для окна «Импорт»
QString dropText(const QStringList &files);    // «2 видео встанут в конец, картинка — на линию времени»

struct Probed {
    QString path;
    core::NewFile file;
    media::Fail fail = media::Fail::None;
    bool noFrames = false;                     // папка, а кадров с номерами в ней нет
};
Probed probe(const QString &path);             // читает диск; из любого потока
QString reason(const Probed &p);               // «Файл занят другой программой.»

}  // namespace fileimport

// Подсказка, пока файлы держат над окном: лист WinDrop
class DropCover : public QWidget {
public:
    explicit DropCover(QWidget *owner);
    void showOver(const QRect &global, const QStringList &files);
    void setZone(bool on) { if (on != isVisible()) setVisible(on); }    // над таймлайном зоны нет: там видно само место
    void moveNames(const QPoint &global);      // список имён едет у мыши
    void hideAll();
    const QString &text() const { return m_text; }
    QWidget *names() const;

protected:
    void paintEvent(QPaintEvent *) override;

private:
    class Names;
    QString m_text;
    Names *m_names;
};
