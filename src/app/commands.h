#pragma once
// Все действия программы одним списком: из него строятся меню и по нему ищутся клавиши.
#include "keys.h"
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

private:
    QList<Command> m_all;
};

// Одно место, где разбираются клавиши: по коду клавиши Windows, поэтому раскладка не важна.
class KeyFilter : public QAbstractNativeEventFilter {
public:
    explicit KeyFilter(Commands &c) : m_commands(c) {}
    std::function<bool(quintptr hwnd)> ours;  // окно, где работают клавиши программы
    std::function<void()> onMenuKey;          // F10
    std::function<bool()> onEscape;           // true — Esc использован
    bool nativeEventFilter(const QByteArray &type, void *message, qintptr *result) override;
    bool handle(const core::Key &k, bool repeat);  // true — клавиша наша

private:
    Commands &m_commands;
};
