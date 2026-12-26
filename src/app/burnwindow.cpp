#include "burnwindow.h"
#include "colorpopup.h"
#include <QKeyEvent>
#include <QSignalBlocker>

using namespace theme;
using Way = core::MaskWay;

BurnWindow::BurnWindow(QWidget *owner, Settings &settings, const BurnSetup &now) : Dialog(owner, tx("burn.title"), 480), m_settings(settings), m_setup(now) {
    constexpr const char *names[] = {"burn.where", "burn.way", "clean.strength", "clean.color"};
    for (int i = 0; i < 4; ++i) m_names[i] = new Label(tx(names[i]), 13, 400, kGray, this);
    m_where = new Segmented(tx("burn.where"), {tx("burn.half"), tx("burn.whole"), tx("burn.box")}, m_setup.where, this);
    m_way = new Segmented(tx("burn.way"), {tx("mask.erase"), tx("mask.blur"), tx("mask.color")}, int(m_setup.look.way), this);
    m_way->setItemEnabled(0, false);               // нейросеть ещё не подключена
    m_way->setToolTip(tx("mask.erase.not.ready"));
    const auto to = [](double v) { return qBound(0, qRound(v) - 1, 119); };        // как «Сила» у маски
    m_slider = new Slider(tx("clean.strength"), to(m_setup.look.strength), 119, this);
    m_number = new NumberField(tx("clean.strength"), m_setup.look.strength, 1, 400, 0, this);
    m_color = new ColorButton(tx("clean.color"), QColor(QString::fromStdString(m_setup.look.color)), this);
    m_cues = new CheckBox(tx("burn.cues"), this);
    m_cues->setChecked(m_setup.look.cues);
    m_note = new Label({}, 13, 400, kGray, this);
    m_note->setWrap(1.45);
    m_cancel = new Button(Button::Normal, tx("cancel"), {}, this);
    m_cancel->setFill(QColor(0x3d, 0x3d, 0x3d));
    m_ok = new Button(Button::Primary, tx("burn.run"), {}, this);
    m_ok->setFontSize(13, 600);
    m_where->onChange = [this](int i) { m_setup.where = BurnSetup::Where(i); check(); if (onWhere) onWhere(); };
    m_way->onChange = [this](int i) { m_setup.look.way = Way(i); place(); };
    connect(m_slider, &QSlider::valueChanged, this, [this](int v) { m_setup.look.strength = v + 1; m_number->setQuiet(v + 1); });
    m_number->onChange = [this, to](double v) { m_setup.look.strength = v; const QSignalBlocker b(m_slider); m_slider->setValue(to(v)); };
    connect(m_color, &QAbstractButton::clicked, this, [this] {
        auto *c = new ColorPopup(this, m_settings, QString::fromStdString(m_setup.look.color));
        c->onLive = c->onDone = [this](const QString &x) {
            m_setup.look.color = x.toStdString();
            QColor q(x.left(7));
            if (x.size() == 9) q.setAlpha(x.mid(7).toInt(nullptr, 16));
            m_color->setColor(q);
        };
        c->openAt(m_color);
    });
    connect(m_cues, &QAbstractButton::toggled, this, [this](bool on) { m_setup.look.cues = on; place(); });
    connect(m_cancel, &QAbstractButton::clicked, this, [this] { close(); });
    connect(m_ok, &QAbstractButton::clicked, this, [this] { m_number->commit(); if (onRun) onRun(); });
    check();
    place();
}

void BurnWindow::check() { m_ok->setEnabled(m_setup.where != BurnSetup::Box || m_boxed); }

void BurnWindow::place() {
    const QRect b = body();
    const int x = b.left() + 20, w = 440, in = x + 92 + 8, wide = w - 100;
    int y = b.top() + kHeader + 4;
    const bool blur = m_setup.look.way == Way::Blur, color = m_setup.look.way == Way::Color;
    const auto row = [&](Label *name) { if (name) name->setGeometry(x, y + 5, 92, 18); const int at = y; y += 28 + 9; return at; };
    m_where->setGeometry(in, row(m_names[0]), wide, 28);
    m_way->setGeometry(in, row(m_names[1]), wide, 28);
    m_names[2]->setVisible(blur);
    m_slider->setVisible(blur);
    m_number->setVisible(blur);
    m_names[3]->setVisible(color);
    m_color->setVisible(color);
    if (blur) { const int at = row(m_names[2]); m_slider->setGeometry(in, at, wide - 46 - 8, 28); m_number->setGeometry(in + wide - 46, at, 46, 28); }
    if (color) m_color->setGeometry(in, row(m_names[3]), 28, 28);
    m_cues->setGeometry(QRect(QPoint(in, row(nullptr) + (28 - m_cues->sizeHint().height()) / 2), m_cues->sizeHint()));
    y += 6;
    m_note->setText(tx(m_setup.look.cues ? "burn.note" : "burn.note.mask"));
    const int high = m_note->heightForWidth(w);
    m_note->setGeometry(x, y, w, high);
    y += high + 18;
    const int ok = m_ok->sizeHint().width(), no = m_cancel->sizeHint().width();
    m_ok->setGeometry(x + w - ok, y, ok, 28);
    m_cancel->setGeometry(x + w - ok - 8 - no, y, no, 28);
    setBodyHeight(y + 28 + 18 - b.top());
    update();
}

void BurnWindow::open() {
    const QSize o = parentWidget()->size(), b = body().size();
    openAt({(o.width() - b.width()) / 2, qBound(0, qRound(o.height() * 64 / 768.), qMax(0, o.height() - b.height()))}, false, false);
}

void BurnWindow::keyPressEvent(QKeyEvent *e) {
    if (e->key() == Qt::Key_Escape && onEscape && onEscape()) return;
    if (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) { if (focusWidget() == m_cancel) m_cancel->click(); else m_ok->click(); return; }
    Dialog::keyPressEvent(e);
}
