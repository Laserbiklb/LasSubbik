#include "timeline.h"
#include "timecode.h"
#include <QContextMenuEvent>
#include <QEvent>
#include <QMouseEvent>
#include <QRegularExpression>
#include "options.h"

using namespace theme;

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
    auto *cutter = tool("cut", tx("tool.cut"), "cut.tool");
    cutter->setCheckable(true);
    auto *magnet = tool("mag", tx("tool.magnet"), "magnet");
    magnet->setFill(QColor(kToolOn));
    // Движение по точкам: поставить точку и ставить их самому при каждой правке
    auto *point = tool("key", tx("points.here"), "key.add");
    point->setToolTip(tx("points.here.tip"));
    m_keys = tool("krec", tx("tool.autokey"), "autokey");
    m_keys->setToolTip(tx("points.each.tip"));
    auto *pen = tool("pen", tx("tool.pen"), "pencil");
    pen->setCheckable(true);
    pen->setToolTip(tx("tool.pen.tip"));
    m_tools = {cursor, cutter, pen, magnet, tool("mrk", tx("tool.marker"), "marker"), point, m_keys};
    m_mic = new RecordButton(this);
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
    m_zoom = new ComboBox(tx("zoom.name"), {tx("zoom.fit"), QStringLiteral("25 %"), QStringLiteral("50 %"), QStringLiteral("200 %"), QStringLiteral("400 %"), QStringLiteral("800 %"), QStringLiteral("1200 %")}, 0, this);
    m_near = new Slider(tx("zoom.name"), 0, 1000, this);
    { const QSignalBlocker quiet(m_near); m_near->setValue(250); }
    m_near->setToolTip(tx("zoom.slider.tip"));
    m_speed = new ComboBox(tx("speed.name"), {QStringLiteral("0,25×"), QStringLiteral("0,5×"), QStringLiteral("0,75×"), QStringLiteral("1×"), QStringLiteral("1,25×"), QStringLiteral("1,5×"), QStringLiteral("2×")}, 3, this);
    m_volume = new Slider(tx("volume.name"), 62, 100, this);
    setMouseTracking(true);
    for (Label *l : {m_time, m_length}) { l->setCursor(Qt::PointingHandCursor); l->setToolTip(tx("time.tip")); }
}

void ToolStrip::showWorks(Commands &c, bool film) {
    for (const auto &[b, id] : m_withKey) b->setEnabled(c.item(id).enabled);
    for (QWidget *w : std::initializer_list<QWidget *>{m_zoom, m_near, m_speed}) w->setEnabled(film);
}

void ToolStrip::updateKeys(Commands &c) { for (const auto &[b, id] : m_withKey) Tooltips::setKey(b, c.key(id)); }

void ToolStrip::setTool(int tool) { for (int i = 0; i < 2; ++i) m_tools[i]->setChecked(i == tool && !m_pencil); }

void ToolStrip::setPencil(bool on) {
    m_pencil = on;
    m_tools[0]->setChecked(!on);
    m_tools[1]->setChecked(false);
    m_tools[2]->setChecked(on);
    for (QWidget *w : std::initializer_list<QWidget *>{m_tools[3], m_tools[4], m_tools[5], m_keys, m_mic, m_prev, m_next, m_full, m_zoom, m_near}) w->setVisible(!on);
    m_penBar->setVisible(on);
    setTab(m_tab);
}

void ToolStrip::setKeys(bool on) {
    m_recording = on;
    m_keys->setFill(on ? QColor(0xc9, 0x3f, 0x43) : QColor());
    m_keys->update();
    setTab(m_tab);
}

void ToolStrip::setVolume(int percent) { m_volume->setValue(percent); }
void ToolStrip::setMagnet(bool on) { m_tools[3]->setFill(on ? QColor(kToolOn) : QColor()); m_tools[3]->setColor(QColor(on ? kWhite : kText)); m_tools[3]->update(); }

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
    static constexpr double steps[] = {1, .25, .5, 2, 4, 8, 12};
    constexpr int kWhole = 250;                                // это место ползунка — весь кадр: левее дальше, правее ближе
    m_zoom->onChange = [&p](int i) { if (i == 0) p.setZoom(core::Zoom{}); else p.setZoom(steps[i]); };
    // По ощущению ровно: каждая четверть пути — примерно вдвое ближе
    connect(m_near, &QSlider::valueChanged, this, [&p](int v) { if (std::abs(v - kWhole) <= 12) p.setZoom(core::Zoom{}); else p.setZoom(v < kWhole ? std::pow(core::Zoom::kMin, double(kWhole - v) / kWhole) : std::pow(core::Zoom::kMax, double(v - kWhole) / (1000 - kWhole))); });
    connect(&p, &Player::zoomChanged, this, [this, &p] {
        const double k = p.zoom().k;
        if (!m_near->isSliderDown()) { const QSignalBlocker quiet(m_near); m_near->setValue(k == 1 ? kWhole : k < 1 ? qRound(kWhole * (1 - std::log(k) / std::log(core::Zoom::kMin))) : qRound(kWhole + (1000 - kWhole) * std::log(k) / std::log(core::Zoom::kMax))); }
        int at = -1;
        for (int i = 0; i < 7; ++i) if (std::abs(steps[i] - k) < .005) at = i;
        m_zoom->setShown(k == 1 ? QString() : QString::number(qRound(k * 100)) + QStringLiteral(" %"), at, k != 1);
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
    connect(m_volume, &QSlider::valueChanged, this, [this](int v) { m_volume->setToolTip(QString::number(v) + QStringLiteral(" %")); update(); });
    m_volume->setToolTip(QString::number(m_volume->value()) + QStringLiteral(" %"));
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
    // Значок выключает звук просмотра и возвращает прежнюю громкость
    if (e->button() == Qt::LeftButton && m_spkX >= 0 && QRect(m_spkX - 4, height() / 2 - 14, 24, 28).contains(e->pos())) {
        if (m_volume->value() > 0) { m_loud = m_volume->value(); m_volume->setValue(0); } else m_volume->setValue(m_loud > 0 ? m_loud : 62);
        update();
        return e->accept();
    }
    QRect seen = m_time->geometry();           // только сами цифры, а не пустое место слева
    if (!m_pencil) seen.setLeft(seen.right() - 80);
    if (e->button() == Qt::LeftButton && (seen.contains(e->pos()) || (m_length->isVisible() && m_length->geometry().contains(e->pos())))) return openTime();
    e->accept();                               // промежуток между кнопками — не пустое место таймлайна
}

void ToolStrip::mouseMoveEvent(QMouseEvent *e) {
    const bool on = m_spkX >= 0 && QRect(m_spkX - 4, height() / 2 - 14, 24, 28).contains(e->pos());
    setCursor(on ? Qt::PointingHandCursor : Qt::ArrowCursor);
    setToolTip(on ? tx(m_volume->value() > 0 ? "volume.off.tip" : "volume.on.tip") : QString());
}

void ToolStrip::contextMenuEvent(QContextMenuEvent *e) {
    if (e->reason() == QContextMenuEvent::Mouse && onCounter && (m_time->geometry().contains(e->pos()) || (m_length->isVisible() && m_length->geometry().contains(e->pos())))) onCounter();
}

void ToolStrip::setTab(Tab t) {
    m_tab = t;
    arrange();
}

QRect ToolStrip::gripPlace() const {
    // На листе «Ручка у края панели» — 336 от левого края
    const int left = m_keys->geometry().right() + 1, right = m_time->geometry().right() - 70;
    return {qBound(left, right >= 550 ? 336 : (left + right) / 2 - 24, qMax(left, right - 48)), 0, 48, 6};
}

void ToolStrip::arrange() {
    const int w = width(), mid = 1 + (height() - 2) / 2;
    auto put = [&](QWidget *b, int x, int bw, int bh) { b->setGeometry(x, mid - bh / 2, bw, bh); };
    if (m_pencil) {                            // лист TabDecorDraw: время — справа от пуска
        for (int i = 0; i < 3; ++i) put(m_tools[i], 10 + 30 * i, 30, 28);
        put(m_penBar, 100, 463, 40);
        const int speed = qMax(52, 10 + int(std::ceil(textWidth(m_speed->shown(), inter()))) + 2 + 20), play = qMax(100 + 463 + 6, w / 2 - 16);
        m_volume->hide();
        m_length->hide();
        m_spkX = -1;
        put(m_play, play, 32, 32);
        m_time->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        m_time->setGeometry(play + 46, mid - 14, 90, 28);
        m_speed->setVisible(w - 10 - speed > play + 46 + 72);
        put(m_speed, w - 10 - speed, speed, 28);
        return update();
    }
    m_time->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_speed->show();
    // Точка движения и «Авто» подписаны словами; места мало — одни значки
    const bool words = w >= 1120;
    m_tools[5]->setKind(words ? Button::Normal : Button::Tool);
    m_tools[5]->setText(words ? tx("tool.point.word") : QString());
    m_keys->setText(words ? tx("tool.auto.word") : QString());
    m_keys->setIconName(words ? QString() : QStringLiteral("krec"));
    m_line2X = -1;
    int x = 10;
    for (int i = 0; i < 7; ++i) {
        if (i == 5) { m_line2X = x + 6; x += 13; }             // движение по точкам — своя группа
        if (i == 3) {                              // курсор, обрезка, карандаш и микрофон, потом черта
            const int mic = qMax(30, m_mic->sizeHint().width());
            put(m_mic, x, mic, 28);
            x += mic;
            m_lineX = x + 6;
            x += 13;
        }
        const int wide = i < 5 || !words ? 30 : 20 + int(std::ceil(textWidth(m_tools[i]->text(), inter()))) + (i == 5 ? 22 : 0);
        put(m_tools[i], x, wide, 28);
        if (!m_tools[i]->isHidden()) x += wide + (i == 5 && words ? 4 : 0);
    }
    const int left = x;
    // «1×» — 52, как в макете; «0,25×» шире, и сдвигается только масштаб слева
    const int speed = qMax(52, 10 + int(std::ceil(textWidth(m_speed->shown(), inter()))) + 2 + 20);
    // Места мало — прячется то, без чего легче обойтись: ползунок масштаба, громкость, длина ролика, масштаб, скорость
    constexpr int kTime = 78;                      // «1:00:00.000» полужирным
    bool near_ = true, volume = true, length = true, zoom = true, pace = true;
    const auto right_ = [&] { return 10 + 28 + (volume ? 122 : 0) + (pace ? 6 + speed : 0) + (zoom ? 6 + 104 : 0) + (near_ ? 8 + 84 : 0); };
    const auto middle = [&] { return kTime + 16 + 28 + 6 + 32 + 6 + 28 + (length ? 16 + kTime : 0); };
    for (bool *x_ : {&near_, &volume, &length, &zoom, &pace}) if (left + 6 + middle() + 6 + right_() > w) *x_ = false;
    m_volume->setVisible(volume);
    m_speed->setVisible(pace);
    m_zoom->setVisible(zoom);
    m_near->setVisible(near_);
    // Справа: масштаб, скорость, громкость, полный экран
    x = w - 10 - 28;
    put(m_full, x, 28, 28);
    m_spkX = -1;
    if (volume) {
        x -= 6 + 4 + 6 + 72;
        put(m_volume, x, 72, 28);
        x -= 6 + 16;
        m_spkX = x;
        x -= 6 + 6;
    }
    if (pace) { x -= 6 + speed; put(m_speed, x, speed, 28); }
    if (zoom) { x -= 6 + 104; put(m_zoom, x, 104, 28); }
    if (near_) { x -= 8 + 84; put(m_near, x, 84, 28); }
    // Посередине: время, назад 28, пуск 32, вперёд 28, длина
    int from = w / 2 - 206 + 140 - kTime;          // левый край видимой надписи времени
    from = qMax(left + 6, qMin(from, x - 6 - middle()));
    const int c = from - (140 - kTime);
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
    if (!m_pencil) for (const int x : {m_lineX, m_line2X}) if (x >= 0) p.fillRect(x, height() / 2 - 9, 1, 18, QColor(0x3c, 0x3c, 0x3c));
    if (m_spkX >= 0) {
        drawIcon(p, m_volume->value() > 0 ? QStringLiteral("spk") : QStringLiteral("spkx"), QRectF(m_spkX, height() / 2 - 8, 16, 16), m_volume->value() > 0 ? QColor(kGray) : QColor(0xff, 0x8a, 0x80));
    }
}
