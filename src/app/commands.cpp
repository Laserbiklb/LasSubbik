#include "commands.h"
#include "app.h"
#include <QAbstractSpinBox>
#include <QApplication>
#include <QTextEdit>
#include <QTimer>
#include "controls.h"
#include <windows.h>

QString keyLabel(const core::Key &k) {
    QString s = QString::fromStdString(core::keyText(k));
    if (s.endsWith(QLatin1String("Space"))) s = s.chopped(5) + tx("key.space");
    return s;
}

Command &Commands::add(const QString &id, const QString &text, std::initializer_list<const char *> keys, std::function<void()> run) {
    Q_ASSERT(!get(id));
    Command c;
    c.id = id;
    c.text = text;
    for (const char *k : keys) c.keys << core::parseKey(k);
    c.run = std::move(run);
    m_all << c;
    return m_all.last();
}

Command *Commands::get(const QString &id) {
    for (Command &c : m_all) if (c.id == id) return &c;
    return nullptr;
}

Command *Commands::byKey(const core::Key &k) {
    for (Command &c : m_all) if (c.keys.contains(k)) return &c;
    return nullptr;
}

bool Commands::trigger(const QString &id) {
    const Command *c = get(id);
    if (!c || !c->run || !enabled(*c)) return false;
    const auto run = c->run;
    noteAction(id);
    run();
    return true;
}

QString Commands::key(const QString &id) {
    const Command *c = get(id);
    return c && !c->keys.isEmpty() ? keyLabel(c->keys.first()) : QString();
}

MenuItem Commands::item(const QString &id) {
    MenuItem m;
    const Command *c = get(id);
    if (!c) { qWarning("Нет команды %s", qPrintable(id)); return m; }
    m.text = c->text;
    m.right = key(id);
    m.enabled = enabled(*c);
    m.checked = c->checked && c->checked();
    m.sub = c->sub;
    m.subWidth = c->subWidth;
    m.run = [this, id] { trigger(id); };
    if (!c->run && !c->sub) m.hint = tx("not.ready");
    return m;
}

QList<MenuItem> Commands::menu(const char *ids) {
    QList<MenuItem> r;
    for (const QString &s : QString::fromLatin1(ids).split(' ', Qt::SkipEmptyParts)) r << (s == u"|" ? MenuItem::separator() : item(s));
    return r;
}

bool KeyFilter::handle(const core::Key &k, bool repeat) {
    const bool plain = !k.ctrl && !k.shift && !k.alt;
    if (k.vk == VK_F10 && plain) { if (onMenuKey && !repeat) onMenuKey(); return true; }
    QWidget *f = QApplication::focusWidget();
    core::Focus where = core::Focus::None;
    if (dynamic_cast<NumberField *>(f) || qobject_cast<QAbstractSpinBox *>(f)) where = core::Focus::Number;
    else if (qobject_cast<QLineEdit *>(f) || qobject_cast<QTextEdit *>(f)) where = core::Focus::Text;
    else if (qobject_cast<QAbstractButton *>(f) || qobject_cast<QAbstractSlider *>(f)) where = core::Focus::Control;
    if (core::keyBelongsToField(k, where)) return false;
    if (k.vk == VK_ESCAPE && plain && onEscape && onEscape()) return true;
    const Command *c = m_commands.byKey(k);
    if (!c) return false;
    if (m_commands.enabled(*c) && c->run && (!repeat || c->repeat)) {
        const QString id = c->id;
        QTimer::singleShot(0, qApp, [this, id] { m_commands.trigger(id); });
    }
    return true;
}

bool KeyFilter::nativeEventFilter(const QByteArray &, void *message, qintptr *result) {
    const MSG *m = static_cast<MSG *>(message);
    if (m->message != WM_KEYDOWN && m->message != WM_SYSKEYDOWN) return false;
    // Открыто меню или окно с вопросом — клавиши его
    if (QApplication::activePopupWidget() || QApplication::activeModalWidget()) return false;
    if (ours && !ours(quintptr(GetAncestor(m->hwnd, GA_ROOT)))) return false;
    core::Key k;
    k.vk = int(m->wParam);
    if (k.vk >= VK_NUMPAD0 && k.vk <= VK_NUMPAD9) k.vk = '0' + k.vk - VK_NUMPAD0;  // цифровой блок — те же цифры
    k.ctrl = GetKeyState(VK_CONTROL) < 0;
    k.shift = GetKeyState(VK_SHIFT) < 0;
    k.alt = GetKeyState(VK_MENU) < 0;
    if (k.vk == VK_CONTROL || k.vk == VK_SHIFT || k.vk == VK_MENU) return false;
    if (!handle(k, m->lParam & (1 << 30))) return false;
    if (result) *result = 0;
    return true;
}
