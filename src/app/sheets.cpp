#include "sheets.h"
#include "controls.h"
#include <functional>

using namespace theme;

namespace {
QWidget *sheet(int w, int h) {
    auto *s = new QWidget;
    s->setFixedSize(w, h);
    QPalette p = s->palette();
    p.setColor(QPalette::Window, QColor(kTop));
    s->setPalette(p);
    s->setAutoFillBackground(true);
    return s;
}
void put(QWidget *w, QWidget *parent, int x, int centerY, QSize size = {}) {
    w->setParent(parent);
    const QSize s = size.isValid() ? size : w->sizeHint();
    w->setGeometry(x, centerY - s.height() / 2, s.width(), s.height());
}
constexpr Look kLooks[] = {Look::Normal, Look::Hover, Look::Down, Look::Focus, Look::Disabled};
}  // namespace

QWidget *kitSheet() {
    QWidget *s = sheet(1640, 690);
    // Место колонок и строк — с листа WinKit
    struct Row { std::function<QWidget *()> make; QSize size; };
    const auto checked = [](Control *c) { c->setCheckable(true); c->setChecked(true); return c; };
    const Row rows[] = {
        {[] { auto *b = new Button(Button::Primary, QStringLiteral("Кнопка")); b->setFontSize(13, 400); b->setPadding(12, 12); return b; }, {}},
        {[] { auto *b = new Button(Button::Normal, QStringLiteral("Кнопка")); b->setPadding(12, 12); return b; }, {}},
        {[] { return new Button(Button::Tool, {}, QStringLiteral("cut")); }, {}},
        {[] { return new Button(Button::Link, QStringLiteral("Все настройки")); }, {94, 28}},
        {[=] { return checked(new Switch({})); }, {}},
        {[] { return new Switch({}); }, {}},
        {[=] { return checked(new CheckBox(QStringLiteral("Галочка"))); }, {}},
        {[] { return new NumberField({}, 56, 0, 100); }, {64, 28}},
        {[] { return new Slider({}, 40); }, {110, 28}},
        {[] { return new ComboBox({}, {QStringLiteral("Arial")}); }, {120, 28}},
        {[] { return new ListRow(QStringLiteral("Строка")); }, {124, 28}},
    };
    int y = 170;
    for (const Row &r : rows) {
        for (int c = 0; c < 5; ++c) {
            QWidget *w = r.make();
            if (auto *b = dynamic_cast<Control *>(w)) b->setLook(kLooks[c]);
            if (auto *b = dynamic_cast<CheckBox *>(w); b && c == 4) b->setChecked(false);
            if (auto *b = dynamic_cast<Slider *>(w)) b->setLook(kLooks[c]);
            if (auto *b = dynamic_cast<TextField *>(w)) b->setLook(kLooks[c]);
            put(w, s, 204 + c * 150, y, r.size);
        }
        y += 46;
    }
    return s;
}

QWidget *kitSheet2() {
    QWidget *s = sheet(1020, 430);
    auto text = [&](const QString &t, Look l, bool bad, int x) {
        auto *f = new TextField({});
        f->setText(t);
        f->setLook(l);
        if (bad) f->setError(QStringLiteral("Такой знак нельзя"));
        put(f, s, x, 124, {210, 28});
    };
    text({}, Look::Normal, false, 244);
    text(QStringLiteral("интервью_ru"), Look::Focus, false, 504);
    text(QStringLiteral("a?b"), Look::Normal, true, 764);
    const QStringList names{QStringLiteral("Все"), QStringLiteral("Персонаж"), QStringLiteral("Реплика")};
    put(new Segmented({}, names), s, 244, 216, {250, 28});
    auto *g = new Segmented({}, {names[0], names[1], QStringLiteral("Выбранные, 3")}, 2);
    g->setItemEnabled(1, false);
    put(g, s, 544, 216, {250, 28});
    put(new ColorButton({}, QColor(0xff, 0xd5, 0x4a)), s, 244, 262);
    auto *c = new ColorButton({}, QColor(0xff, 0xd5, 0x4a));
    c->setLook(Look::Focus);
    put(c, s, 320, 262);
    return s;
}
