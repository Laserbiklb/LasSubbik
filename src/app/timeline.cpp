#include "timeline.h"
#include "timecode.h"
#include <QContextMenuEvent>
#include <QEvent>

using namespace theme;

namespace { constexpr int kHead = 212, kRuler = 24, kScroll = 16, kStripH = 40; }

ToolStrip::ToolStrip(Commands &commands, QWidget *parent) : QWidget(parent) {
    auto tool = [&](const char *icon, const QString &name, const QString &cmd) {
        auto *b = new Button(Button::Tool, {}, QString::fromLatin1(icon), this);
        b->setAccessibleName(name);
        b->resize(b->sizeHint());
        const Command *c = commands.get(cmd);
        if (c && c->run) {
            b->setToolTip(name);
            Tooltips::setKey(b, commands.key(cmd));
            m_withKey << qMakePair(b, cmd);
            connect(b, &QAbstractButton::clicked, this, [&commands, cmd] { commands.trigger(cmd); });
        } else {
            b->setNotReady();
            b->setToolTip(tx("not.ready.named").arg(name));
        }
        return b;
    };
    auto *cursor = tool("cur", tx("tool.cursor"), "cursor");
    cursor->setCheckable(true);
    cursor->setChecked(true);
    auto *magnet = tool("mag", tx("tool.magnet"), "magnet");
    magnet->setColor(QColor(kAccent));
    m_keys = tool("krec", tx("tool.autokey"), "autokey");
    m_tools = {cursor, tool("cut", tx("tool.cut"), "cut.tool"), tool("pen", tx("tool.pen"), "pencil"), magnet, tool("mrk", tx("tool.marker"), "marker"), m_keys};
    m_keys->hide();
    m_prev = tool("prev", tx("play.prev"), "frame.prev");
    m_next = tool("next", tx("play.next"), "frame.next");
    m_full = tool("full", tx("view.full"), "full");
    m_play = new Button(Button::Play, {}, QStringLiteral("play"), this);
    m_play->setNotReady();
    m_play->setAccessibleName(tx("play.play"));
    m_play->setToolTip(tx("not.ready.named").arg(tx("play.play")));
    const QString zero = QString::fromStdString(core::formatTime(0));
    m_time = new Label(zero, 13, 600, kText, this);
    m_time->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_length = new Label(zero, 13, 400, kGray, this);
    m_zoom = new ComboBox(tx("zoom.name"), {tx("zoom.fit")}, 0, this);
    m_speed = new ComboBox(tx("speed.name"), {QStringLiteral("1×")}, 0, this);
    m_volume = new Slider(tx("volume.name"), 62, 100, this);
    m_zoom->setNotReady();
    m_speed->setNotReady();
    m_volume->setNotReady();
}

void ToolStrip::updateKeys(Commands &c) { for (const auto &[b, id] : m_withKey) Tooltips::setKey(b, c.key(id)); }

void ToolStrip::setFrames(bool on) {
    const QString zero = on ? QStringLiteral("0") : QString::fromStdString(core::formatTime(0));
    m_time->setText(zero);
    m_length->setText(zero);
}

void ToolStrip::contextMenuEvent(QContextMenuEvent *e) {
    if (e->reason() == QContextMenuEvent::Mouse && onCounter && (m_time->geometry().contains(e->pos()) || (m_length->isVisible() && m_length->geometry().contains(e->pos())))) onCounter();
}

void ToolStrip::setTab(Tab t) {
    m_keys->setVisible(t == Tab::Clean || t == Tab::Pro);
    arrange();
}

QRect ToolStrip::gripPlace() const {
    // На листе «Ручка у края панели» — 336 от левого края
    const int left = (m_keys->isHidden() ? m_tools[4] : m_keys)->geometry().right() + 1, right = m_time->geometry().right() - 70;
    return {qBound(left, right >= 550 ? 336 : (left + right) / 2 - 24, qMax(left, right - 48)), 0, 48, 6};
}

void ToolStrip::arrange() {
    const int w = width(), mid = 1 + (height() - 2) / 2;
    auto put = [&](QWidget *b, int x, int bw, int bh) { b->setGeometry(x, mid - bh / 2, bw, bh); };
    int x = 10;
    for (int i = 0; i < 6; ++i) {
        if (i == 3) { m_lineX = x + 6; x += 13; }
        put(m_tools[i], x, 30, 28);
        if (!m_tools[i]->isHidden()) x += 30;
    }
    const int left = x;
    // Справа: масштаб, скорость, громкость, полный экран
    x = w - 10 - 28;
    put(m_full, x, 28, 28);
    // Места мало (таймлайн между панелями) — громкость прячется первой, длина ролика второй
    const bool volume = w >= 860, length = w >= 760;
    m_volume->setVisible(volume);
    m_spkX = -1;
    if (volume) {
        x -= 6 + 4 + 6 + 72;
        put(m_volume, x, 72, 28);
        x -= 6 + 16;
        m_spkX = x;
        x -= 6 + 6;
    }
    x -= 6 + 52;
    put(m_speed, x, 52, 28);
    x -= 6 + 104;
    put(m_zoom, x, 104, 28);
    const int right = x;
    // Посередине: время 150, назад 28, пуск 32, вперёд 28, длина 150, между ними по 6
    int c = w / 2 - 206;
    const int need = 70 + 10 + 6 + 28 + 6 + 32 + 6 + 28 + (length ? 6 + 10 + 70 : 0);
    int from = c + 70;  // левый край видимой надписи времени
    from = qMax(left + 6, qMin(from, right - 6 - need));
    c = from - 70;
    m_time->setGeometry(c, mid - 14, 140, 28);
    put(m_prev, c + 156, 28, 28);
    put(m_play, c + 190, 32, 32);
    put(m_next, c + 228, 28, 28);
    m_length->setVisible(length);
    m_length->setGeometry(c + 272, mid - 14, 90, 28);
    update();
}

void ToolStrip::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(rect(), QColor(kPanel));
    p.fillRect(0, 0, width(), 1, QColor(kTop));
    p.fillRect(0, height() - 1, width(), 1, QColor(kTop));
    p.fillRect(m_lineX, height() / 2 - 9, 1, 18, QColor(0x3c, 0x3c, 0x3c));
    if (m_spkX >= 0) {
        p.setOpacity(kDisabled);
        drawIcon(p, QStringLiteral("spk"), QRectF(m_spkX, height() / 2 - 8, 16, 16), QColor(kGray));
    }
}

TimelinePanel::TimelinePanel(engine::Engine &engine, Commands &commands, QWidget *parent) : QWidget(parent) {
    m_strip = new ToolStrip(commands, this);
    m_view = new EngineView(engine, engine::TimelineScene{}, this);
    m_addTrack = new Button(Button::Link, tx("track.add"), QStringLiteral("plus"), this);
    m_addTrack->setFontSize(12, 400);
    m_addTrack->setIconSize(13);
    m_addTrack->setGap(5);
    m_addTrack->setColor(QColor(kGray));
    m_addTrack->setNotReady();
    m_fit = new Button(Button::Link, {}, QStringLiteral("fit"), this);
    m_fit->setIconSize(14);
    m_fit->setColor(QColor(kGray));
    m_fit->setNotReady();
    m_fit->setToolTip(tx("not.ready.named").arg(tx("timeline.fit")));
    m_scale = new Slider(tx("timeline.scale"), 44, 100, this);
    m_scale->setGray(true);
    m_scale->setNotReady();
}

void TimelinePanel::resizeEvent(QResizeEvent *) {
    const int w = width(), h = height();
    m_strip->setGeometry(0, 0, w, kStripH);
    m_view->setGeometry(kHead, kStripH, qMax(1, w - kHead), qMax(1, h - kStripH - kScroll));
    m_addTrack->setGeometry(12, kStripH, m_addTrack->sizeHint().width(), kRuler);
    m_scale->setGeometry(w - 10 - 80, h - kScroll, 80, kScroll);
    m_fit->setGeometry(w - 10 - 80 - 10 - 14, h - kScroll, 14, kScroll);
    updateScene();
}

bool TimelinePanel::event(QEvent *e) {
    if (e->type() == QEvent::DevicePixelRatioChange || e->type() == QEvent::ParentChange || e->type() == QEvent::Show) updateScene();
    return QWidget::event(e);
}

void TimelinePanel::updateScene() {
    auto s = std::get<engine::TimelineScene>(m_view->scene());
    if (s.scale == devicePixelRatioF()) return;
    s.scale = devicePixelRatioF();
    m_view->setScene(s);
}

void TimelinePanel::paintEvent(QPaintEvent *) { QPainter(this).fillRect(rect(), QColor(kPanel)); }
