#pragma once
// Добавление файлов: что это за файл, чем он стал на таймлайне и почему не добавился. Файлы читаются в стороне.
#include "psd.h"
#include "sequence.h"
#include "reader.h"
#include <QObject>
#include <QStringList>
#include <QWidget>
#include <functional>

namespace fileimport {

enum class Kind { Video, Audio, Image, Subs, Project, Other };
Kind kindOf(const QString &path);              // по расширению — для слов, пока файл держат над окном
QString soundFilter();                         // «Добавить музыку»
QString videoFilter();                         // «Заменить»
QString imageFilter();
QString filter();                              // для окна «Импорт»
QString dropText(const QStringList &files);    // «2 видео встанут в конец, картинка — на линию времени»

struct Probed {
    QString path;
    core::NewFile file;
    media::Fail fail = media::Fail::None;
    std::vector<media::SubTrack> subs;         // дорожки субтитров внутри видео
    // Файл Photoshop: каждый слой — картинка в папке данных проекта. Пути уже известны, файлы пишет saveLayers
    std::shared_ptr<const core::Psd> psd;
    struct Cut { core::NewFile file; int layer = 0, left = 0, top = 0; };      // left, top — откуда начинается в самом слое; бывает меньше нуля
    std::vector<Cut> layers;
    bool blends = false;                       // есть режимы наложения
    std::vector<core::NewFile> files() const;  // что встанет на таймлайн
    bool noFrames = false;                     // папка, а кадров с номерами в ней нет
};
Probed probe(const QString &path);             // читает диск; из любого потока
// Записать слои; из любого потока. Ложь — не записалось
bool saveLayers(Probed &p, const core::fs::path &data);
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
