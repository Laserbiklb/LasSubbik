#pragma once
// «В видео есть свои субтитры»: какую дорожку вставить. Лист WinSubsIn.
#include "controls.h"
#include "dialog.h"
#include "reader.h"

namespace subsin {
// Дорожка в списке: «Английский, с оформлением», несколько видео — впереди имя файла
struct Track { QString path; int stream = -1; QString name; };
struct Source { QString path; std::vector<media::SubTrack> subs; };
std::vector<Track> tracks(const std::vector<Source> &videos);
int pictures(const std::vector<Source> &videos);   // дорожек картинками
}  // namespace subsin

class SubsInWindow : public Dialog {
public:
    SubsInWindow(QWidget *owner, const QStringList &tracks, int pictures, std::function<void(int)> put);
    void ask();
    ComboBox *list() const { return m_list; }
    Button *yes() const { return m_yes; }
    Button *no() const { return m_no; }
    QString note() const { return m_note ? m_note->text() : QString(); }

protected:
    void keyPressEvent(QKeyEvent *e) override;

private:
    ComboBox *m_list;
    Label *m_note = nullptr;
    Button *m_yes, *m_no;
    std::function<void(int)> m_put;
};
