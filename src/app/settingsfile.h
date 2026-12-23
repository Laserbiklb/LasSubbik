#pragma once
// Настройки в файл и из файла (.lsubsettings). Ключи сервисов, папки, видеокарта и звуковые устройства в него не попадают: у другого компьютера они свои.
#include "commands.h"
#include "dialog.h"
#include "options.h"

namespace settingsfile {
enum Group { Keys, Words, Prompts, Other, Panels };
enum class Read { Ok, Broken, Newer };
inline constexpr int kFormat = 1;

QByteArray pack(const Settings &s, const core::KeyMap &keys);
Read unpack(const QByteArray &file, QJsonObject &out);    // лишнее и непонятное отбрасывается
QList<Group> groups(const QJsonObject &pack);             // что в файле есть
QString title(const QJsonObject &pack, Group g);
struct Took { int words = 0, keys = 0; bool full = false; };
Took apply(const QJsonObject &pack, const QList<Group> &what, Settings &s, Commands &c);

core::KeyMap::Saved keysFrom(const QJsonObject &o);
QJsonObject keysTo(const core::KeyMap &m);
}  // namespace settingsfile

// Окно с галочками: лист WinPort
class TransferWindow : public Dialog {
public:
    TransferWindow(QWidget *owner, const QString &title, const QString &lead, const QList<QPair<QString, bool>> &items, const QString &note, const QString &yes, std::function<void(QList<int>)> run);
    void ask();
    const QList<CheckBox *> &checks() const { return m_checks; }
    Button *yes() const { return m_yes; }
    Button *no() const { return m_no; }

protected:
    void keyPressEvent(QKeyEvent *e) override;

private:
    void accept();
    QList<CheckBox *> m_checks;
    Button *m_yes, *m_no;
    std::function<void(QList<int>)> m_run;
};
