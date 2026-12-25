#pragma once
// Все действия программы одним списком: из него строятся меню и по нему ищутся клавиши.
#include "hotkeys.h"
#include "popup.h"
#include <QAbstractNativeEventFilter>
#include <QSet>
#include <functional>

struct Command {
    QString id;
    QString text;                    // «Открыть проект…»
    QList<core::Key> keys;
    std::function<void()> run;       // нет — функция ещё не готова
    std::function<bool()> enabled;   // нет — доступна всегда
    std::function<bool()> checked;
    std::function<QList<MenuItem>()> sub;
    int subWidth = 0;
    bool repeat = false;             // держать клавишу — повторять
};

QString keyLabel(const core::Key &k);

class Commands {
public:
    Command &add(const QString &id, const QString &text, std::initializer_list<const char *> keys = {}, std::function<void()> run = {});
    Command *get(const QString &id);
    Command *byKey(const core::Key &k);
    bool enabled(const Command &c) const { return (c.run || c.sub) && (!c.enabled || c.enabled()); }
    bool trigger(const QString &id);
    QString key(const QString &id);  // первая клавиша — для меню и подсказок
    MenuItem item(const QString &id);
    // «a b | c» — пункты по порядку, черта — разделитель
    QList<MenuItem> menu(const char *ids);
    const QList<Command> &all() const { return m_all; }
    // Клавиши правятся здесь; после правки — apply: новые клавиши видны в меню и подсказках
    core::KeyMap &map() { return m_map; }
    void apply();
    std::function<void()> onKeys;
    std::function<bool(const QString &id)> refuse;   // правда — сейчас нельзя: идёт запись
    int pressed = 0;                 // какой клавишей позвали; 0 — кнопкой или из меню

private:
    void sync();
    QList<Command> m_all;
    core::KeyMap m_map;
};

// Одно место, где разбираются клавиши: по коду клавиши Windows, поэтому раскладка не важна.
class KeyFilter : public QAbstractNativeEventFilter {
public:
    explicit KeyFilter(Commands &c) : m_commands(c) {}
    enum class Reach { None, Few, All };      // Few — «Настройки» и другие окна, которые не мешают: отмена, повтор, сохранение, F1
    std::function<Reach(quintptr hwnd)> ours; // окно, где работают клавиши программы
    // Ждём клавишу для команды: всё нажатое идёт сюда. win — вместе с клавишей Windows
    std::function<void(const core::Key &k, bool win)> capture;
    std::function<void()> onMenuKey;          // F10
    std::function<bool(const core::Key &k, bool repeat)> first;     // раньше команд, но после поля ввода; true — клавиша взята
    std::function<void()> onModifier;         // нажали или отпустили Ctrl, Shift, Alt
    std::function<bool()> onEscape;           // true — Esc использован
    bool nativeEventFilter(const QByteArray &type, void *message, qintptr *result) override;
    bool handle(const core::Key &k, bool repeat, Reach reach = Reach::All);  // true — клавиша наша

private:
    Commands &m_commands;
};
