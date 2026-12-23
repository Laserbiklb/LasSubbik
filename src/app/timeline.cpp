#include "timeline.h"
#include "timecode.h"
#include <QContextMenuEvent>
#include <QEvent>
#include <QMouseEvent>
#include <QRegularExpression>
#include "options.h"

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
    m_play->setAccessibleName(tx("play.play"));
    m_play->setToolTip(tx("play.play"));
    Tooltips::setKey(m_play, commands.key("play"));
    m_withKey << qMakePair(m_play, QStringLiteral("play"));
    connect(m_play, &QAbstractButton::clicked, this, [&commands] { commands.trigger("play"); });
    const QString zero = QString::fromStdString(core::formatTime(0));
    m_time = new Label(zero, 13, 600, kText, this);
    m_time->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_length = new Label(zero, 13, 400, kGray, this);
    m_zoom = new ComboBox(tx("zoom.name"), {tx("zoom.fit"), QStringLiteral("200 %"), QStringLiteral("400 %"), QStringLiteral("800 %"), QStringLiteral("1200 %")}, 0, this);
    m_speed = new ComboBox(tx("speed.name"), {QStringLiteral("0,25×"), QStringLiteral("0,5×"), QStringLiteral("0,75×"), QStringLiteral("1×"), QStringLiteral("1,25×"), QStringLiteral("1,5×"), QStringLiteral("2×")}, 3, this);
    m_volume = new Slider(tx("volume.name"), 62, 100, this);
}

void ToolStrip::updateKeys(Commands &c) { for (const auto &[b, id] : m_withKey) Tooltips::setKey(b, c.key(id)); }

void ToolStrip::setFrames(bool on) { m_frames = on; refreshTime(); }

void ToolStrip::refreshTime() {
    const auto say = [&](std::int64_t t) {
        if (m_frames) return QString::number(m_player ? m_player->grid().frame(t) : 0);
        return QString::fromStdString(core::formatTime(double(t) / double(core::kFlicks)));
    };
    m_time->setText(say(m_player ? m_player->place() : 0));
    m_length->setText(say(m_player ? m_player->end() : 0));
}

void ToolStrip::setPlayer(Player &p, Settings &s) {
    m_player = &p;
    connect(&p, &Player::moved, this, [this] { refreshTime(); });
    const auto state = [this, &p] {
        m_play->setIconName(p.playing() ? QStringLiteral("pause") : QStringLiteral("play"));
        const QString name = tx(p.playing() ? "play.pause" : "play.play");
        m_play->setAccessibleName(name);
        m_play->setToolTip(name);
    };
    connect(&p, &Player::stateChanged, this, state);
    static constexpr double steps[] = {1, 2, 4, 8, 12};
    m_zoom->onChange = [&p](int i) { if (i == 0) p.setZoom(core::Zoom{}); else p.setZoom(steps[i]); };
    connect(&p, &Player::zoomChanged, this, [this, &p] {
        const double k = p.zoom().k;
        int at = -1;
        for (int i = 0; i < 5; ++i) if (std::abs(steps[i] - k) < .005) at = i;
        m_zoom->setShown(k <= 1 ? QString() : QString::number(qRound(k * 100)) + QStringLiteral(" %"), at, k > 1);
    });
    static constexpr double speeds[] = {.25, .5, .75, 1, 1.25, 1.5, 2};
    m_speed->onChange = [&p](int i) { p.setSpeed(speeds[i]); };
    connect(&p, &Player::speedChanged, this, [this, &p] {
        const int at = int(std::find(std::begin(speeds), std::end(speeds), p.speed()) - std::begin(speeds));
        m_speed->setShown({}, at, p.speed() != 1);
        arrange();
    });
    m_volume->setValue(option(s, "volume").toInt());
    p.setVolume(m_volume->value());
    connect(m_volume, &QSlider::valueChanged, this, [&p, &s](int v) { p.setVolume(v); s.set(QStringLiteral("volume"), v); });
    p.setQuality(option(s, "quality").toString());
    m_zoom->more = [&p, &s] {
        QList<MenuItem> l{MenuItem::separator()};
        MenuItem head;
        head.text = tx("quality.name");
        head.enabled = false;
        l << head;
        const QString now = option(s, "quality").toString();
        for (const char *name : {"quality.auto", "quality.full", "quality.half", "quality.quarter"}) {
            const char *id = name + 8;
            MenuItem m;
            m.text = tx(name);
            m.checked = now == QLatin1String(id);
            m.run = [&p, &s, id] { s.set(QStringLiteral("quality"), QString::fromLatin1(id)); p.setQuality(QString::fromLatin1(id)); };
            l << m;
        }
        return l;
    };
    refreshTime();
}

void ToolStrip::openTime() {
    if (m_field || !m_player || m_player->empty()) return;
    m_player->pause();
    m_field = new TextField(tx("time.go"), this);
    m_field->setAlignment(Qt::AlignRight);
    m_field->setGeometry(m_time->geometry().right() - 99, m_time->geometry().center().y() - 13, 108, 28);
    m_field->setText(m_time->text());
    m_field->installEventFilter(this);
    connect(m_field, &QLineEdit::textEdited, m_field, [this] { if (m_field->hasError()) m_field->setError({}); });
    connect(m_field, &QLineEdit::returnPressed, this, [this] {
        // В счётчике кадры — простое число тоже кадр
        QString t = m_field->text().trimmed();
        static const QRegularExpression number(QStringLiteral("^[+\\-−]?\\d+$"));
        if (m_frames && number.match(t).hasMatch()) t += QLatin1Char('k');
        if (m_player->goTo(t)) return closeTime();
        m_field->setError(tx("time.bad"));
        if (onBadTime) onBadTime();
    });
    m_field->show();
    m_field->setFocus();
    m_field->selectAll();
}

void ToolStrip::closeTime() {
    if (!m_field) return;
    TextField *f = m_field;
    m_field = nullptr;                        // уход фокуса придёт сюда же
    f->hide();
    f->deleteLater();
}

bool ToolStrip::eventFilter(QObject *o, QEvent *e) {
    if (o == m_field) {
        if (e->type() == QEvent::FocusOut && static_cast<QFocusEvent *>(e)->reason() != Qt::PopupFocusReason) closeTime();
        else if (e->type() == QEvent::KeyPress && static_cast<QKeyEvent *>(e)->key() == Qt::Key_Escape) { closeTime(); return true; }
    }
    return QWidget::eventFilter(o, e);
}

void ToolStrip::mousePressEvent(QMouseEvent *e) {
    QRect seen = m_time->geometry();           // только сами цифры, а не пустое место слева
    seen.setLeft(seen.right() - 80);
    if (e->button() == Qt::LeftButton && (seen.contains(e->pos()) || (m_length->isVisible() && m_length->geometry().contains(e->pos())))) return openTime();
    QWidget::mousePressEvent(e);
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
    // «1×» — 52, как в макете; «0,25×» шире, и сдвигается только масштаб слева
    const int speed = qMax(52, 10 + int(std::ceil(textWidth(m_speed->shown(), inter()))) + 2 + 20);
    x -= 6 + speed;
    put(m_speed, x, speed, 28);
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

void TimelinePanel::setCursor(double seconds) {
    auto s = std::get<engine::TimelineScene>(m_view->scene());
    if (s.cursor == seconds) return;
    s.cursor = seconds;
    m_view->setScene(s);
}

void TimelinePanel::setStripes(std::vector<engine::TimelineScene::Stripe> stripes) {
    auto s = std::get<engine::TimelineScene>(m_view->scene());
    if (s.stripes == stripes) return;
    s.stripes = std::move(stripes);
    m_view->setScene(s);
}

void TimelinePanel::paintEvent(QPaintEvent *) { QPainter(this).fillRect(rect(), QColor(kPanel)); }
