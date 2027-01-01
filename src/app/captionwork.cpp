// Окно программы и надпись на видео: рамка под мышью, тяга, меню, текст на месте. Лист WinCtxText.
#include "captionwork.h"
#include "captiondrag.h"
#include "caret.h"
#include "letterlook.h"
#include "cueplace.h"
#include "mainwindow.h"
#include "presets.h"
#include <QApplication>
#include <QClipboard>
#include <QLineEdit>
#include <QTextEdit>
#include <QTimer>

namespace {
constexpr double kReach = 9, kPad = 5;             // ручка ловится с 9 точек экрана; поле рамки вокруг текста
}  // namespace

QCursor wayCursor(double dx, double dy) {          // двусторонняя стрелка вдоль этого направления
    const double a = std::remainder(std::atan2(dy, dx) * 180 / 3.14159265358979, 180);
    return QCursor(std::abs(a) < 22.5 ? Qt::SizeHorCursor : std::abs(a) > 67.5 ? Qt::SizeVerCursor : a > 0 ? Qt::SizeFDiagCursor : Qt::SizeBDiagCursor);
}

// ---------------------------------------------------------------- поле правки поверх видео

// На таймлайне это поле с рамкой, а на видео — прозрачный лист поверх просмотра: поле спрятано, печатают прямо в надписи,
// видны только курсор ввода и выделение. Щелчок мимо надписи проходит сквозь лист
class VideoText : public QWidget {
public:
    VideoText(QWidget *owner, const core::Cue &c, const core::Grid &g, bool original, bool lane) : QWidget(owner, Qt::Tool | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint), m_lane(lane) {
        setAttribute(Qt::WA_TranslucentBackground);
        editor = new CueEditor(c, g, false, original, this, true);
        editor->onResize = [this] { if (onPlace) onPlace(); };
        if (lane) return;
        editor->resize(300, 100);
        editor->move(-5000, 0);                    // за краем окна: клавиши получает, а не виден
        connect(editor->field(), &QTextEdit::cursorPositionChanged, this, [this] { wake(); });
        connect(editor->field(), &QTextEdit::selectionChanged, this, [this] { wake(); });
        m_blink.setInterval(qMax(200, QApplication::cursorFlashTime() / 2));
        connect(&m_blink, &QTimer::timeout, this, [this] { m_on = !m_on; update(); });
        m_blink.start();
    }
    // Где надпись: всё — в точках этого окна
    struct View { std::shared_ptr<letters::CaretMap> map; QPolygonF sheet; double x = 0, y = 0, kx = 1, ky = 1; };
    void show(View v) { m_view = std::move(v); layOut(); }
    void at(const QPointF &p) { if (const auto b = byteAt(p)) put(*b, false); }
    CueEditor *editor;
    std::function<void()> onPlace;
    using QWidget::show;

protected:
    void paintEvent(QPaintEvent *) override {
        if (m_lane) return;
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0, 0, 0, 1));            // почти прозрачное: мышь попадает сюда, а не в просмотр
        p.drawPolygon(m_view.sheet);
        p.setBrush(QColor(0x4a, 0x90, 0xff, 105));
        for (const QPolygonF &q : m_marks) p.drawPolygon(q);
        if (!m_on || m_marks.size() || m_bar.isNull()) return;
        // Светлая черта в тёмной кайме: видна и на белых буквах, и на чёрных
        p.setPen(QPen(QColor(0, 0, 0, 170), 4, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(m_bar);
        p.setPen(QPen(QColor(theme::kWhite), 2, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(m_bar);
    }
    void mousePressEvent(QMouseEvent *e) override {
        if (m_lane) return QWidget::mousePressEvent(e);
        const auto b = byteAt(e->position());
        if (!b) return;
        editor->field()->setFocus();
        if (e->button() == Qt::RightButton) return editor->field()->openMenu(e->globalPosition().toPoint(), editor->field()->positionAt(*b));
        if (e->button() == Qt::LeftButton) put(*b, e->modifiers() & Qt::ShiftModifier);
    }
    void mouseMoveEvent(QMouseEvent *e) override { if (!m_lane && e->buttons() & Qt::LeftButton && !m_word) if (const auto b = byteAt(e->position())) put(*b, true); }
    void mouseReleaseEvent(QMouseEvent *) override { m_word = false; }
    void mouseDoubleClickEvent(QMouseEvent *e) override {
        if (m_lane || e->button() != Qt::LeftButton) return;
        if (const auto b = byteAt(e->position())) put(*b, false);
        QTextCursor c = editor->field()->textCursor();
        c.select(QTextCursor::WordUnderCursor);
        editor->field()->setTextCursor(c);
        m_word = true;                             // рука дрогнула — слово остаётся выделенным
    }

private:
    std::optional<std::size_t> byteAt(const QPointF &p) const {
        if (!m_view.map || m_view.map->empty()) return {};
        return m_view.map->at({(p.x() - m_view.x) / m_view.kx, (p.y() - m_view.y) / m_view.ky});
    }
    void put(std::size_t byte, bool on) {
        QTextCursor c = editor->field()->textCursor();
        c.setPosition(editor->field()->positionAt(byte), on ? QTextCursor::KeepAnchor : QTextCursor::MoveAnchor);
        editor->field()->setTextCursor(c);
    }
    void wake() { m_on = true; m_blink.start(); layOut(); }
    void layOut() {
        const auto here = [this](const letters::Point &q) { return QPointF(m_view.x + q.x * m_view.kx, m_view.y + q.y * m_view.ky); };
        QList<QPolygonF> marks;
        QLineF bar;
        if (m_view.map) {
            const CueField *f = editor->field();
            const QTextCursor c = f->textCursor();
            if (const auto b = m_view.map->caret(f->byteAt(c.position()), f->tail())) bar = {here(b->top), here(b->bottom)};
            if (c.hasSelection()) for (const auto &q : m_view.map->marks(f->byteAt(c.selectionStart()), f->byteAt(c.selectionEnd()))) marks << QPolygonF({here(q[0]), here(q[1]), here(q[2]), here(q[3])});
        }
        if (marks == m_marks && bar == m_bar && m_view.sheet == m_sheet && m_on) { if (!m_fresh) return; }
        m_fresh = false;
        m_marks = std::move(marks);
        m_bar = bar;
        m_sheet = m_view.sheet;
        setCursor(Qt::IBeamCursor);
        update();
    }
    const bool m_lane;
    bool m_on = true, m_word = false, m_fresh = true;
    View m_view;
    QTimer m_blink;
    QList<QPolygonF> m_marks;
    QPolygonF m_sheet;
    QLineF m_bar;
};

// ---------------------------------------------------------------- углы и сетка: листы StCorners, StGrid

FormBar::FormBar(QWidget *owner) : QWidget(owner, Qt::Tool | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint | Qt::WindowDoesNotAcceptFocus) {
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_ShowWithoutActivating);
    m_flat = new Button(Button::Normal, tx("form.flat"), {}, this);
    m_flat->setFill(QColor(theme::kToolOn));
    m_done = new Button(Button::Primary, tx("form.done"), {}, this);
    for (Button *b : {m_flat, m_done}) b->setFocusPolicy(Qt::NoFocus);
    connect(m_flat, &QAbstractButton::clicked, this, [this] { if (onFlat) onFlat(); });
    connect(m_done, &QAbstractButton::clicked, this, [this] { if (onDone) onDone(); });
}
void FormBar::setText(const QString &s) {
    m_text = s;
    const int w = int(std::ceil(theme::textWidth(s, theme::inter(13)))), a = m_flat->sizeHint().width(), b = m_done->sizeHint().width();
    resize(QSize(14 + w + 10 + a + 10 + b + 6, 40) + QSize(2 * kShadow, 2 * kShadow));
    m_flat->setGeometry(kShadow + 24 + w, kShadow + 6, a, 28);
    m_done->setGeometry(kShadow + 34 + w + a, kShadow + 6, b, 28);
    m_shadow = {};
    update();
}
void FormBar::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    if (m_shadow.isNull() || m_shadow.devicePixelRatio() != devicePixelRatioF()) m_shadow = softShadow(size(), devicePixelRatioF(), 8, kShadow, 6, 128, kShadow / 4.);
    p.drawPixmap(0, 0, m_shadow);
    const QRectF b = body();
    theme::round(p, b, 8, QColor(0x2a, 0x2a, 0x2a));
    theme::innerLine(p, b, 8, 1, QColor(theme::kPopupEdge));
    theme::text(p, QRectF(b.left() + 14, b.top(), b.width(), b.height()), Qt::AlignLeft | Qt::AlignVCenter, m_text, theme::inter(13), QColor(theme::kText));
}

std::optional<letters::Form> MainWindow::formOf(const core::Project &p, const core::Id &id) {
    if (const auto c = p.get<core::Clip>(id)) {
        const auto t = p.get<core::Track>(c->track);
        const std::int64_t at = m_player->place();
        const double shape = shapeOf(c->media);
        if (!t || !t->visible || t->locked || t->type != int(core::TrackType::Image) || shape <= 0 || at < c->start || at >= c->start + c->length) return {};
        return letters::pictureForm(p, *c, shape, at);
    }
    const bool mark = id == core::kMark;
    if (mark && core::markOf(p).corners) return {};            // место выбирает программа
    const auto s = mark ? markShown(p) : captionShown(p, id);
    return s ? std::optional(letters::Form(letters::lay(s->text, s->style, p.settings()->width, p.settings()->height, *letters::systemFonts()), s->style)) : std::nullopt;
}
// Где на кадре надпись, что едет за маской
core::Ride MainWindow::rideOfCue(const core::Project &p, const core::Id &id) const { 
    if (const auto k = p.get<core::Clip>(id)) return core::rideNow(p, k->bind, m_player->place());
    if (id == core::kMark) { const core::WaterMark m = core::markOf(p); return core::markRides(p, m, m_player->place()) ? core::rideNow(p, m.bind, m_player->place()) : core::Ride(); }
    const auto c = p.get<core::Cue>(id);
    return c ? core::rideNow(p, c->bind, m_player->place()) : core::Ride();
}
// Знак правится как реплика: проект из него одного, а потом обратно
bool MainWindow::onMark(core::Project &p, const std::function<bool(core::Project &)> &f) {
    const core::WaterMark m = core::markOf(p);
    core::Project stage = core::markStage(p, m);
    if (!f(stage)) return false;
    core::setMark(p, core::markFrom(stage, m));
    return true;
}
bool MainWindow::leans(const core::Project &p, const core::Id &id) const { if (id == core::kMark) return letters::leansEver(core::markStage(p, core::markOf(p)), id); return p.get<core::Clip>(id) ? letters::pictureLeans(p, id) : letters::leansEver(p, id); }
bool MainWindow::bent(const core::Project &p, const core::Id &id) const { if (id == core::kMark) return letters::bentEver(core::markStage(p, core::markOf(p)), id); return p.get<core::Clip>(id) ? letters::pictureBent(p, id) : letters::bentEver(p, id); }
bool MainWindow::straighten(core::Project &p, const core::Id &id, bool mesh) { if (id == core::kMark) return onMark(p, [&](core::Project &q) { return letters::straighten(q, id, mesh); }); return p.get<core::Clip>(id) ? letters::straightenPicture(p, id, mesh) : letters::straighten(p, id, mesh); }

QPointF MainWindow::toView(const letters::Point &q) const {
    const core::Rect f = m_player->frameRect();
    const auto s = m_workspace->project().settings();
    return {f.x + q.x * f.w / s->width, f.y + q.y * f.h / s->height};
}

bool MainWindow::captionTab() const { return m_tab == Tab::Subs; }
bool MainWindow::pictureForm() const { return m_tab == Tab::Decor && m_forming != Forming::None && bool(m_workspace->project().get<core::Clip>(m_formed)); }
LookTab *MainWindow::lookNow() const { return m_look; }
// На «Субтитрах» мышь берёт надписи, на «Видео и картинках» — углы и сетку картинки, которую правят
bool MainWindow::captionFirst(const QPointF &px) {
    if (m_take) return false;
    if (pictureForm()) { const auto [id, hit] = captionAt(px); return id == m_formed && hit.what; }
    return captionTab();
}

void MainWindow::setForming(const core::Id &id, Forming f) {
    if (f != Forming::None) {
        if (m_voice->refuse()) return;
        stopFrameBox();
        finishText(true);
        if (m_player->playing()) m_player->pause();
        if (!formOf(m_workspace->project(), id)) return;
        if (!(id == core::kMark) && !m_timeline->picked().contains(id)) m_timeline->setPicked(m_timeline->unit(id));
    }
    if (f == m_forming && (f == Forming::None || id == m_formed)) return;
    m_forming = f;
    m_formed = f == Forming::None ? core::Id() : id;
    QTimer::singleShot(0, this, [this] { if (m_look) m_look->refresh(); showPro(); });      // кнопка «Углы» или «Сетка» нажата
    if (f == Forming::None) {
        if (m_formBar) m_formBar->hide();
        if (!m_videoText) m_textPlace.stop();
    } else {
        if (!m_formBar) {
            m_formBar = new FormBar(this);
        }
        {                                                      // полоска одна с масками
            m_formBar->onDone = [this] { setForming({}, Forming::None); };
            m_formBar->onFlat = [this] { const bool mesh = m_forming == Forming::Mesh; const core::Id c = m_formed; changeForm([c, mesh](core::Project &p) { return straighten(p, c, mesh); }, mesh ? "step.form.mesh.off" : "step.form.corners.off"); };
        }
        m_formBar->setText(tx(f == Forming::Mesh ? "form.mesh" : "form.corners"));
        placeFormBar();
        m_formBar->show();
        m_textPlace.start(40, this);
        // Enter заканчивает правку: он не должен достаться полю в панели. Меню, закрываясь, возвращает курсор туда же
        const auto away = [this] { if (m_forming != Forming::None && qobject_cast<QLineEdit *>(QApplication::focusWidget())) setFocus(); };
        away();
        QTimer::singleShot(0, this, away);
    }
    showGrips(m_workspace->project());
    showHint();
    m_hint->unflash();
}
void MainWindow::placeFormBar() {
    if ((m_forming == Forming::None && m_maskPull == CleanTab::Pull::None) || !m_formBar) return;
    const QRect at(m_preview->mapToGlobal(QPoint((m_preview->width() - m_formBar->width()) / 2, 12 - FormBar::kShadow)), m_formBar->size());
    if (m_formBar->geometry() != at) m_formBar->setGeometry(at);
}
void MainWindow::checkForming(const core::Project &p) {
    if (m_forming == Forming::None) return;
    const bool mark = m_formed == core::kMark, here = mark ? m_tab == Tab::Decor && !m_pencil && m_decor->what() == DecorTab::What::Mark : (p.get<core::Clip>(m_formed) ? m_tab == Tab::Decor : captionTab()) && m_timeline->picked().contains(m_formed);
    if (!here || previewFull() || m_player->empty() || m_player->recording() || m_videoText || !formOf(p, m_formed)) return setForming({}, Forming::None);
    m_formBar->flat()->setEnabled(m_forming == Forming::Mesh ? bent(p, m_formed) : leans(p, m_formed));
}
bool MainWindow::changeForm(const std::function<bool(core::Project &)> &f, const char *title, const char *refused) {
    if (m_voice->refuse()) return false;
    core::Project p = m_workspace->project();
    if (!f(p)) { if (refused) m_hint->flash(tx(refused), 5000); return false; }
    m_workspace->edit(std::move(p), tx(title));
    showGrips(m_workspace->project());
    return true;
}

CueEditor *MainWindow::videoText() const { return m_videoText ? m_videoText->editor : nullptr; }

void MainWindow::editOnLane(const core::Id &id) {
    if (m_voice->refuse()) return;
    const auto c = m_workspace->project().get<core::Cue>(id);
    if (!c) return;
    m_player->pause();
    if (m_player->cursor() < c->start || m_player->cursor() >= c->end) m_player->go(c->start, false);       // печатают — видно и на кадре
    openText(id, true);
}
void MainWindow::editOnVideo(const core::Id &id) { if (!m_voice->refuse()) openText(id, false); }

void MainWindow::openText(const core::Id &id, bool lane) {
    finishText(true);
    m_cues->finish(true);                          // реплику правят в одном месте: из двух полей второе стёрло бы первое
    const auto c = m_workspace->project().get<core::Cue>(id);
    const auto t = c ? m_workspace->project().get<core::Track>(c->track) : nullptr;
    if (!t || t->locked || (!lane && (!t->visible || !captionShown(m_workspace->project(), id)))) return;       // надписи на кадре нет
    m_textLane = lane;
    m_player->pause();
    if (!m_timeline->picked().contains(id)) m_timeline->setPicked(m_timeline->unit(id));
    m_videoText = new VideoText(this, *c, core::Grid(m_workspace->project()), optionOn(m_settings, "showOriginal"), lane);
    m_typedOf = id;
    m_typedWas = core::richOf(*c);
    CueEditor *e = m_videoText->editor;
    m_videoText->onPlace = [this] { placeText(); };
    e->onLetters = [this] { showLetters(); };
    e->field()->onRemember = [this](const QString &w) { rememberWord(w); };
    e->field()->setSpelling(m_text);
    e->onLive = [this, id] { if (!m_videoText) return; m_cues->onLive(id, m_videoText->editor->text()); if (!m_textLane) placeText(); };
    e->onDone = [this](int) { finishText(true); m_preview->setFocus(); };
    e->onCancel = [this] { finishText(false); m_preview->setFocus(); };
    placeText();
    m_videoText->show();
    m_videoText->activateWindow();
    if (lane) e->begin(); else { e->field()->setFocus(); e->field()->moveCursor(QTextCursor::End); e->onLive(); }       // анимации на время правки стоят
    // Правка заканчивается щелчком по пустому месту просмотра или таймлайна. Панели, меню и окна её не закрывают:
    // поправили там вид букв — клавиши возвращаются в текст, если только не печатают число или название
    m_textFocus = connect(qApp, &QApplication::focusChanged, this, [this](QWidget *, QWidget *now) {
        if (m_videoText && !(now && m_videoText->isAncestorOf(now))) backToText();
    });
    m_textPlace.start(40, this);
    showGrips(m_workspace->project());
    showHint();
}

void MainWindow::backToText() {
    if (m_textBack) return;
    m_textBack = true;
    QTimer::singleShot(30, this, [this] {
        m_textBack = false;
        if (!m_videoText || m_videoText->isAncestorOf(QApplication::focusWidget())) return;
        if (QApplication::mouseButtons() != Qt::NoButton || QApplication::activePopupWidget()) return backToText();       // тянут ползунок, открыто меню
        const QWidget *top = QApplication::activeWindow(), *on = QApplication::focusWidget();
        if (!top || (top != this && top != m_videoText) || qobject_cast<const QLineEdit *>(on) || qobject_cast<const QTextEdit *>(on)) return;
        m_videoText->activateWindow();
        m_videoText->editor->field()->setFocus();
    });
}

// Поле едет за надписью: сдвинули окно, приблизили кадр
void MainWindow::placeText() {
    if (!m_videoText) return;
    CueEditor *e = m_videoText->editor;
    const core::Project &p = m_workspace->project();
    if (m_textLane) {                              // поверх реплики на таймлайне: не уже её видимой части и удобное для текста
        const QRect bar = m_timeline->barRect(e->id()), area = m_timeline->viewRect();
        if (bar.isNull()) return;
        const int w = qBound(200, qMax(260, bar.width()), qMax(200, area.width() - 8));
        e->resize(w, 100);
        const int high = e->wantedHeight();
        e->resize(w, high);
        const QRect at(qBound(area.left() + 4, bar.left(), qMax(area.left() + 4, area.right() - w - 3)), qBound(area.top(), bar.center().y() - high / 2, qMax(area.top(), area.bottom() - high)), w, high);
        if (m_videoText->geometry() != at) m_videoText->setGeometry(at);
        return;
    }
    {   // лист — на весь просмотр, а надпись — какой она стала от набранного
        core::Project now = p;
        putTyped(now);
        const auto s = captionShown(now, e->id());
        if (!s) return;
        const double k = m_preview->devicePixelRatioF();
        const core::Rect f = m_player->frameRect();
        const int w = p.settings()->width, h = p.settings()->height;
        core::RichText t = s->text;
        const bool none = e->text().text.empty();
        if (none) t = {"x", {}};                                // всё стёрли: курсор стоит там, где будет первая буква
        VideoText::View v{std::make_shared<letters::CaretMap>(t, letters::lay(t, s->style, w, h, *letters::systemFonts()), s->style, s->ride ? &*s->ride : nullptr), {}, f.x / k, f.y / k, double(f.w) / w / k, double(f.h) / h / k};
        letters::Shown shown = *s;
        shown.text = t;
        const core::FrameBox b = captionBox(p, shown);
        for (int i = 0; i < 4; ++i) v.sheet << QPointF(v.x + b.x[i] * v.kx, v.y + b.y[i] * v.ky);
        const QRect at(m_preview->mapToGlobal(QPoint(0, 0)), m_preview->size());
        if (m_videoText->geometry() != at) m_videoText->setGeometry(at);
        m_videoText->show(std::move(v));
        return;
    }
}

void MainWindow::putTyped(core::Project &p) const {
    const CueEditor *e = m_videoText ? m_videoText->editor : m_cues ? m_cues->editor() : nullptr;
    const auto was = e ? p.get<core::Cue>(e->id()) : nullptr;
    if (!was) return;
    const core::RichText t = e->text();
    if (t.text.empty()) return;
    // В этом проекте буквы уже изменили — панель показывает, что выйдет
    if (const auto own = m_workspace->project().get<core::Cue>(e->id()); own && own->words.dump() != was->words.dump()) return;
    core::Cue c = *was;
    c.text = t.text;
    c.words = t.words.empty() ? core::Json() : core::toJson(t.words);
    if (c.text == was->text && c.words.dump() == was->words.dump()) return;
    p.put(std::move(c));
}
void MainWindow::writeOpen() {
    if (m_cues && m_cues->editor()) m_cues->writeText();
    if (m_videoText) if (const core::RichText t = m_videoText->editor->text(); !t.text.empty()) m_cues->onText(m_videoText->editor->id(), t);
}
void MainWindow::settleField(bool keep) {
    const QPointer<QLineEdit> f = qobject_cast<QLineEdit *>(QApplication::focusWidget());
    if (!f || !f->isModified() || dynamic_cast<Dialog *>(f->window())) return;
    if (m_cues && m_cues->editor() && m_cues->editor()->under() == f) return;      // английский запишет сама строка: без фокуса она закроется
    f->clearFocus();
    if (keep && f && f->isVisible()) f->setFocus(Qt::OtherFocusReason);
}
void MainWindow::followTyped(const core::Project &p) {
    CueEditor *e = m_videoText ? m_videoText->editor : m_cues ? m_cues->editor() : nullptr;
    const auto c = e ? p.get<core::Cue>(e->id()) : nullptr;
    if (!c) { m_typedOf = {}; return; }
    const core::RichText now = core::richOf(*c);
    if (!(m_typedOf == e->id())) { m_typedOf = e->id(); m_typedWas = now; return; }
    if (now == m_typedWas) return;
    m_typedWas = now;
    e->field()->follow(now);
    if (m_videoText && !m_textLane) placeText();
}
void MainWindow::closeText() { if (m_cues) m_cues->finish(true); finishText(true); }

void MainWindow::finishText(bool write) {
    if (!m_videoText) return;
    VideoText *old = std::exchange(m_videoText, nullptr);
    disconnect(m_textFocus);
    if (m_forming == Forming::None) m_textPlace.stop();
    const core::RichText t = old->editor->text();
    const core::Id id = old->editor->id();
    if (write && !t.text.empty()) m_cues->onText(id, t);
    m_cues->onLive({}, {});
    old->hide();
    old->deleteLater();
    showLetters();
    showGrips(m_workspace->project());
    showHint();
}

// ---------------------------------------------------------------- рамка и мышь

std::optional<letters::Shown> MainWindow::captionShown(const core::Project &p, const core::Id &id) {
    for (auto &s : letters::shownAt(p, letters::cuesAt(p, m_player->place()), m_player->place(), *letters::systemFonts())) if (s.cue->id == id) return s;
    return {};
}
core::FrameBox MainWindow::captionBox(const core::Project &p, const letters::Shown &s) const {
    const core::Rect f = m_player->frameRect();
    return letters::captionBox(s, p.settings()->width, p.settings()->height, *letters::systemFonts(), f.w > 0 ? kPad * m_preview->devicePixelRatioF() * p.settings()->width / f.w : 0);
}

// Лист, чью форму тянут: угол, точка сетки, сам лист или, пока тянут углы, вся надпись. Пусто — мимо него
std::optional<letters::CaptionHit> MainWindow::formHit(const core::Project &p, const QPointF &px) {
    using H = letters::CaptionHit;
    const auto form = m_forming == Forming::None ? std::nullopt : formOf(p, m_formed);
    if (!form) return {};
    const double k = m_preview->devicePixelRatioF();
    const QSize s = m_player->pixels();
    const core::Ride ride = rideOfCue(p, m_formed);
    int near_ = -1;
    double least = 1e9;
    const auto pin = [&](const QPointF &q, int i) { const double dx = std::abs(q.x() - px.x()), dy = std::abs(q.y() - px.y()); if (std::max(dx, dy) <= kReach * k && dx + dy < least) { least = dx + dy; near_ = i; } };
    if (m_forming == Forming::Mesh) {
        const auto pins = form->pins();
        for (std::size_t i = 0; i < pins.size(); ++i) { const core::Spot q = ride.plane(pins[i].x, pins[i].y); pin(toView({q.x, q.y}), int(i)); }
        if (near_ >= 0) return H{H::Pin, near_};
        const core::Rect f = m_player->frameRect();
        double u = 0, v = 0;
        const core::Spot own = ride.back({(px.x() - f.x) * p.settings()->width / f.w, (px.y() - f.y) * p.settings()->height / f.h});
        if (!ride.flat() && form->at(own.x, own.y, u, v)) return H{H::Leaf, -1, u, v};
    } else {
        const auto b = core::boxInView(core::carried(leanBox(p, *form), ride), *p.settings(), m_player->frameRect(), s.width(), s.height(), engine::PreviewScene::kGripInset * k);
        for (int i = 0; i < 4; ++i) pin({b.x[i], b.y[i]}, i);
        if (near_ >= 0) return H{H::Lean, near_};
        const auto sides = core::boxInView(core::carried(leanBox(p, *form), ride), *p.settings(), m_player->frameRect(), s.width(), s.height(), core::kFree);
        if (letters::captionHit(b, s.width(), s.height(), px.x(), px.y(), 0, 0, &sides).what == H::Body) return H{H::Body, -1};
        if (form->bent() && !ride.flat()) {                    // дуга выходит за прямые между углами
            const core::Rect f = m_player->frameRect();
            const core::Spot own = ride.back({(px.x() - f.x) * p.settings()->width / f.w, (px.y() - f.y) * p.settings()->height / f.h});
            double u = 0, v = 0;
            if (form->at(own.x, own.y, u, v)) return H{H::Body, -1};
        }
    }
    return {};
}

// Что под мышью. Ручки выбранной и той, над которой мышь уже стоит, главнее всего; дальше — верхняя надпись.
// Выбрана другая — эту можно взять только целиком. Запертых мышь не замечает
std::pair<core::Id, letters::CaptionHit> MainWindow::captionAt(const QPointF &px) {
    using H = letters::CaptionHit;
    if (!(captionTab() || pictureForm()) || previewFull() || m_player->empty() || m_player->recording()) return {};
    const core::Project &p = m_workspace->project();
    const auto all = letters::shownAt(p, letters::cuesAt(p, m_player->place()), m_player->place(), *letters::systemFonts());
    const double k = m_preview->devicePixelRatioF();
    const QSize s = m_player->pixels();
    const core::Picked &picked = m_timeline->picked();
    if (const auto h = formHit(p, px)) return h->what == H::Body && p.get<core::Clip>(m_formed) ? std::pair<core::Id, H>() : std::pair<core::Id, H>(m_formed, *h);      // сначала — та, чей лист тянут
    if (!captionTab()) return {};                  // надписи берут на «Субтитрах»
    const bool any = std::any_of(all.begin(), all.end(), [&](const auto &x) { return picked.contains(x.cue->id); });
    std::pair<core::Id, H> best, held;
    for (auto i = all.rbegin(); i != all.rend(); ++i) {
        const auto t = p.get<core::Track>(i->cue->track);
        if (!t || t->locked || (i->ride && i->ride->flat()) || (m_forming != Forming::None && i->cue->id == m_formed)) continue;
        const auto b = core::boxInView(captionBox(p, *i), *p.settings(), m_player->frameRect(), s.width(), s.height(), engine::PreviewScene::kGripInset * k);
        const auto sides = core::boxInView(captionBox(p, *i), *p.settings(), m_player->frameRect(), s.width(), s.height(), core::kFree);
        H h = letters::captionHit(b, s.width(), s.height(), px.x(), px.y(), kReach * k, engine::PreviewScene::kTurnFar * k, &sides);
        if (!h.what) continue;
        const bool mine = picked.contains(i->cue->id), over = i->cue->id == m_captionOver;
        if (h.what != H::Body && mine) return {i->cue->id, h};
        if (h.what != H::Body && over && !any && !held.second.what) held = {i->cue->id, h};
        if (any && !mine) h = {H::Body, -1};
        if (!best.second.what) best = {i->cue->id, h};
    }
    return held.second.what ? held : best;
}

void MainWindow::captionGrips(const core::Project &p, engine::PreviewScene::Grips &g) {
    g.handles = false;
    if (!captionTab() || previewFull() || m_player->empty() || m_player->recording() || m_videoText) return;
    core::Id shown = m_caption ? m_caption->id : m_captionOver;
    if (!shown && m_timeline->picked().size() == 1 && !m_player->playing()) shown = *m_timeline->picked().begin();      // рамка выбранного видна всегда, а на «Субтитрах» — пока ролик стоит
    if (!shown && m_timeline->picked().size() < 2 && m_forming == Forming::None) return;       // рисовать нечего: надписи не раскладываем
    int picked = 0;
    const auto all = letters::shownAt(p, letters::cuesAt(p, m_player->place()), m_player->place(), *letters::systemFonts());
    for (const auto &s : all) picked += m_timeline->picked().contains(s.cue->id);
    for (const auto &s : all) {
        if (m_forming != Forming::None && s.cue->id == m_formed) {                     // лист виден всё время
            formGrips(p, g);
        }
        else if (m_forming != Forming::None && s.cue->id == shown) g.more.push_back(captionBox(p, s));
        else if (s.cue->id == shown) { g.box = captionBox(p, s); g.handles = g.free = true; }
        else if (picked > 1 && m_timeline->picked().contains(s.cue->id)) g.more.push_back(captionBox(p, s)), g.free = true;       // у нескольких рамки видны всегда
    }
    if (m_caption && m_caption->drag) { g.lineX = m_caption->drag->lineX(); g.lineY = m_caption->drag->lineY(); }
}

void MainWindow::formGrips(const core::Project &p, engine::PreviewScene::Grips &g) {
    const auto form = formOf(p, m_formed);
    if (!form) return;
    const core::Ride ride = rideOfCue(p, m_formed);
    if (m_forming == Forming::Corners) { g.box = core::carried(leanBox(p, *form), ride); g.handles = g.corners = g.free = true; for (const auto &l : form->edge()) { auto &to = g.lines.emplace_back(); for (const auto &q : l) to.push_back(ride.plane(q.x, q.y)); } return; }
    for (const auto &l : form->lines()) { auto &to = g.lines.emplace_back(); for (const auto &q : l) to.push_back(ride.plane(q.x, q.y)); }
    for (const auto &q : form->pins()) { g.knots.push_back(char(form->mesh().knot(int(g.pins.size())))); g.pins.push_back(ride.plane(q.x, q.y)); }
}

// Углы перспективы с полем; у согнутой — на самом её крае, без поля
core::FrameBox MainWindow::leanBox(const core::Project &p, const letters::Form &form) const {
    const core::Rect f = m_player->frameRect();
    core::FrameBox b = form.straight();
    const auto q = form.corners(f.w > 0 && !form.bent() ? kPad * m_preview->devicePixelRatioF() * p.settings()->width / f.w : 0);
    for (std::size_t i = 0; i < 4; ++i) { b.x[i] = q[i].x; b.y[i] = q[i].y; }
    return b;
}

// Новая точка сетки у надписи, картинки или вотермарки: через это место идут новые линии, форма та же
void MainWindow::addFormPoint(const QPointF &px) {
    if (m_forming != Forming::Mesh || m_voice->refuse()) return;
    const core::Id id = m_formed;
    const core::Project &now = m_workspace->project();
    const auto form = formOf(now, id);
    const core::Rect f = m_player->frameRect();
    const auto s = now.settings();
    double u = 0, v = 0;
    const core::Spot own = rideOfCue(now, id).back({(px.x() - f.x) * s->width / std::max(1, f.w), (px.y() - f.y) * s->height / std::max(1, f.h)});
    const bool on = form && form->at(own.x, own.y, u, v);
    changeForm([&](core::Project &p) {
        if (!on) return false;
        if (id == core::kMark) return onMark(p, [&](core::Project &stage) { letters::unbend(stage, id, *letters::systemFonts()); return letters::splitMesh(stage, id, 0, u, v); });
        if (const auto c = p.get<core::Clip>(id)) { letters::unbendPicture(p, id, shapeOf(c->media)); return letters::splitPicture(p, id, m_player->place(), u, v); }
        letters::unbend(p, id, *letters::systemFonts());
        return letters::splitMesh(p, id, m_player->place(), u, v);
    }, "step.form.mesh", "form.line.no");
}
// Лист или мелкая ручка: точка встанет. На узле она уже есть
bool MainWindow::freeOfKnot(const letters::CaptionHit &hit) {
    if (hit.what != letters::CaptionHit::Pin) return hit.what == letters::CaptionHit::Leaf;
    const auto form = formOf(m_workspace->project(), m_formed);
    return form && !form->mesh().knot(hit.corner);
}
MenuItem MainWindow::pointItem(const QPointF &px) {
    MenuItem i;
    i.text = tx("form.point.add");
    i.run = [this, px] { addFormPoint(px); };
    return i;
}

bool MainWindow::pressCaption(const QPointF &px, Qt::KeyboardModifiers k) {
    if (!(captionTab() || pictureForm()) || previewFull()) return false;
    using H = letters::CaptionHit;
    finishText(true);
    auto [id, hit] = captionAt(px);
    if (!hit.what) {                               // мимо — выделение снято
        if (!m_timeline->picked().empty()) m_timeline->setPicked({});
        m_captionOver = {};
        showGrips(m_workspace->project());
        return false;
    }
    if (m_player->playing()) m_player->pause();
    if (!m_timeline->picked().contains(id)) m_timeline->setPicked(m_timeline->unit(id));
    m_captionOver = id;
    if (m_forming == Forming::Mesh && hit.shape() && (k & Qt::AltModifier)) { addFormPoint(px); return true; }
    if (hit.what == H::Corner && (k & Qt::ControlModifier)) hit.what = H::Lean;         // угол перспективы без особого режима
    m_caption.emplace(CaptionPress{px, id, hit, bool(k & Qt::ShiftModifier), nullptr, nullptr});
    showGrips(m_workspace->project());
    return true;
}

void MainWindow::pullCaption(const QPointF &px, Qt::KeyboardModifiers k) {
    if (!m_caption) return;
    const core::Rect f = m_player->frameRect();
    const core::Project &p = m_workspace->project();
    const auto inFrame = [&](const QPointF &q) { return QPointF((q.x() - f.x) * p.settings()->width / f.w, (q.y() - f.y) * p.settings()->height / f.h); };
    const auto picture = p.get<core::Clip>(m_caption->id);
    if (!m_caption->drag && !m_caption->shape) {
        if ((px - m_caption->px).manhattanLength() < 4 * m_preview->devicePixelRatioF()) return;
        if (m_voice->refuse()) { m_caption.reset(); return; }
        const QPointF q = inFrame(m_caption->px);
        if (picture) m_caption->shape = std::make_unique<letters::PictureDrag>(p, m_caption->id, m_caption->hit, shapeOf(picture->media), q.x(), q.y(), core::KeyPlace{m_player->place(), m_autokey});
        else m_caption->drag = std::make_unique<letters::CaptionDrag>(p, m_timeline->picked(), m_caption->id, m_caption->hit, m_caption->shift, q.x(), q.y(), m_player->place(), letters::systemFonts(), m_autokey);
    }
    const QPointF q = inFrame(px);
    const bool even = (k & Qt::ControlModifier) && (k & Qt::AltModifier) && (k & Qt::ShiftModifier);
    const core::Project &now = m_caption->shape ? m_caption->shape->to(q.x(), q.y(), even) : m_caption->drag->to({q.x(), q.y(), bool(k & Qt::ShiftModifier), optionOn(m_settings, "magnet") != bool(k & Qt::ControlModifier), even});
    m_player->showLive(now, m_player->cursor());
    // Числа в панели догоняют мышь чуть реже: на каждое движение она пересчитывалась дольше самого кадра
    if (restPanel()) return showGrips(now);
    else m_look->show(now, m_timeline->picked(), m_timeline->taken());
    showGrips(now);
}

bool MainWindow::restPanel() {
    if (m_panelAt.isValid() && m_panelAt.elapsed() < 66) return true;
    m_panelAt.start();
    return false;
}

void MainWindow::dropCaption() {
    const auto press = std::exchange(m_caption, {});
    if (!press) return;
    using H = letters::CaptionHit;
    if (press->shape) {
        if (core::same(press->shape->now(), m_workspace->project()) || !m_workspace->edit(press->shape->now(), tx(press->hit.what == H::Lean ? "step.form.corners" : "step.form.mesh"))) { m_player->showLive(m_workspace->project(), m_player->cursor()); showPro(); }
    } else if (press->drag) {
        const char *title = press->hit.what == H::Lean ? "step.form.corners" : press->hit.shape() ? "step.form.mesh" : press->hit.what == H::Turn ? "step.caption.turn" : press->hit.what == H::Body ? "step.caption.move" : press->shift ? "step.caption.stretch" : press->hit.what == H::Side ? "step.caption.frame" : "step.caption.size";
        const bool changed = !core::same(press->drag->now(), m_workspace->project());
        if (!changed || !m_workspace->edit(press->drag->now(), tx(title))) { m_player->showLive(m_workspace->project(), m_player->cursor()); showSubs(); showPro(); }
        else {
            if (press->drag->parted()) m_messages->show(core::MessageKind::Info, tx("caption.parted"), tx("caption.parted.text"));
            // Панель встаёт на тот вид, который двигали
            if (const auto c = m_workspace->project().get<core::Cue>(press->id); c && lookNow()->level() != core::Level::Cue) lookNow()->setLevel(core::levelOf(m_workspace->project(), *c));
        }
    }
    showGrips(m_workspace->project());
}

bool MainWindow::cancelCaption() {
    const auto press = std::exchange(m_caption, {});
    if (!press || (!press->drag && !press->shape)) return false;
    m_player->showLive(m_workspace->project(), m_player->cursor());
    showSubs();
    showPro();
    showGrips(m_workspace->project());
    return true;
}

std::optional<QCursor> MainWindow::overCaption(const QPointF &px, Qt::KeyboardModifiers mods) {
    using H = letters::CaptionHit;
    const auto [id, hit] = captionAt(px);
    if (!(id == m_captionOver)) { m_captionOver = id; showGrips(m_workspace->project()); }
    if (hit.what == H::None) return {};
    if (hit.what == H::Turn) return turnCursor();
    if (hit.what == H::Lean || hit.what == H::Pin || (hit.what == H::Corner && (mods & Qt::ControlModifier))) return QCursor(Qt::CrossCursor);
    if (hit.what == H::Body || hit.what == H::Leaf) return QCursor(Qt::SizeAllCursor);
    const auto s = captionShown(m_workspace->project(), id);
    if (!s) return {};
    const core::FrameBox b = captionBox(m_workspace->project(), *s);
    if (hit.what == H::Corner) { const core::Way w = core::cornerWay({b.x[0], b.x[1], b.x[2], b.x[3]}, {b.y[0], b.y[1], b.y[2], b.y[3]}, hit.corner); return wayCursor(w.x, w.y); }
    const int k = (hit.corner + 1) % 4;            // поперёк стороны
    return wayCursor(b.y[k] - b.y[hit.corner], b.x[hit.corner] - b.x[k]);
}

// Двойной щелчок: по стороне со своим размером — вернуть по тексту, иначе — правка текста
bool MainWindow::twiceCaption(const QPointF &px) {
    using H = letters::CaptionHit;
    const auto [id, hit] = captionAt(px);
    m_caption.reset();
    if (m_forming == Forming::Mesh && hit.shape()) { if (freeOfKnot(hit)) addFormPoint(px); return true; }        // по листу сетки — новая точка
    if (hit.shape()) return false;                 // второе нажатие по углу — обычное
    if (!hit.what || hit.what == H::Turn) return hit.what;
    if (hit.what == H::Side && !m_voice->refuse()) {
        core::Project p = m_workspace->project();
        if (letters::resetSide(p, id, hit.corner % 2)) { m_workspace->edit(std::move(p), tx("step.caption.frame")); showGrips(m_workspace->project()); return true; }
    }
    editOnVideo(id);
    if (m_videoText) m_videoText->at(px / m_preview->devicePixelRatioF());     // курсор — куда щёлкнули
    return true;
}

// Alt + стрелки: на единицу кадра, с Shift — на десять. Зажатая клавиша — один шаг отмены
bool MainWindow::nudgeCaption(int dx, int dy, bool repeat) {
    if (!captionTab() || m_timeline->picked().empty() || m_player->empty() || m_voice->refuse()) return false;
    core::Id cue = m_timeline->taken();
    core::Project p = m_workspace->project();
    const auto all = letters::cuesAt(p, m_player->place());
    const auto here = [&](const core::Id &id) { return std::any_of(all.begin(), all.end(), [&](const auto &c) { return c->id == id; }); };
    if (!here(cue) || !m_timeline->picked().contains(cue)) { cue = {}; for (const auto &c : all) if (m_timeline->picked().contains(c->id)) cue = c->id; }
    if (!cue) return false;
    if (m_player->playing()) m_player->pause();
    if (!repeat) ++m_nudge;
    if (letters::nudge(p, m_timeline->picked(), cue, m_player->place(), dx, dy, letters::systemFonts(), m_autokey)) m_workspace->edit(std::move(p), tx("step.caption.move"), QStringLiteral("nudge %1").arg(m_nudge));
    showGrips(m_workspace->project());
    return true;
}

// ---------------------------------------------------------------- меню

void MainWindow::copyLook(const core::Id &id) {
    if (const auto kind = core::presetKind(m_workspace->project(), id)) m_presetCopied = std::pair(*kind, core::presetOf(m_workspace->project(), id));      // вставится и в таймлайне
    if (const auto c = m_workspace->project().get<core::Cue>(id)) { m_lookCopied = core::styleAt(m_workspace->project(), *c, m_player->place()); m_lookPicture = false; m_hint->flash(tx("cue.look.copied")); }
    else if (const auto k = m_workspace->project().get<core::Clip>(id)) { m_lookCopied = core::lookAt(*k, m_player->place()); m_lookPicture = true; m_hint->flash(tx("cue.look.copied")); }
}
void MainWindow::pasteLook() { pasteLook(m_timeline->picked()); }
void MainWindow::pasteLook(const core::Picked &to) {
    if (!m_lookCopied || m_voice->refuse()) return;
    core::Project p = m_workspace->project();
    if (m_lookCopied->bend) letters::dropMesh(p, core::Level::Cue, to);       // изгиб и сетка вместе не бывают
    // Между надписью и картинкой переходит общее: обводки, тень, фон, сияние, эффекты и изгиб
    const core::Restyle all = [&](core::CueStyle &s) { s = core::dressed(s, *m_lookCopied); }, some = core::sharedOnly(all);
    std::vector<core::Id> pictures;
    for (const core::Id &id : to) if (const auto c = p.get<core::Clip>(id)) if (const auto t = p.get<core::Track>(c->track); t && t->type == int(core::TrackType::Image)) pictures.push_back(id);
    const core::KeyPlace at{m_player->place(), false, true};
    bool any = core::restyleAt(p, core::Level::Cue, to, at, m_lookPicture ? some : all);
    if (!pictures.empty()) any = core::restyleLook(p, pictures, at, m_lookPicture ? all : some) || any;
    if (any) m_workspace->edit(std::move(p), tx("cue.look.paste"));
}

void MainWindow::copyAbove() {
    if (m_voice->refuse()) return;
    core::Project p = m_workspace->project();
    const core::Picked fresh = core::copyAbove(p, m_timeline->picked(), {.image = tx("track.images").toStdString(), .subs = tx("track.subs").toStdString(), .masks = tx("track.masks").toStdString(), .drawings = tx("track.drawings").toStdString()});
    if (fresh.empty() || !m_workspace->edit(std::move(p), tx("step.duplicate"))) return;
    m_timeline->setPicked(fresh);
    m_messages->show(core::MessageKind::Info, tx(fresh.size() > 1 ? "caption.copies" : "caption.copy"));
}

// «Форма» надписи или картинки
MenuItem MainWindow::formItem(const core::Id &id) {
    MenuItem form;
    form.text = tx("cue.shape");
    form.sub = [this, id] {
        QList<MenuItem> f;
        const auto add = [&](const char *text, bool on, bool can, std::function<void()> run) { MenuItem m; m.text = tx(text); m.checked = on; m.enabled = can; m.run = std::move(run); f << m; };
        const auto mode = [&](const char *text, Forming what) { const bool on = m_forming == what && m_formed == id; add(text, on, true, [this, id, what, on] { setForming(on ? core::Id() : id, on ? Forming::None : what); }); };
        mode("form.corners.pull", Forming::Corners);
        mode("form.mesh.pull", Forming::Mesh);
        f << MenuItem::separator();
        add("step.form.corners.off", false, leans(m_workspace->project(), id), [this, id] { changeForm([id](core::Project &p) { return straighten(p, id, false); }, "step.form.corners.off"); });
        add("step.form.mesh.off", false, bent(m_workspace->project(), id), [this, id] { changeForm([id](core::Project &p) { return straighten(p, id, true); }, "step.form.mesh.off"); });
        return f;
    };
    return form;
}

QList<MenuItem> MainWindow::captionMenu(const core::Id &id) {
    const auto c = m_workspace->project().get<core::Cue>(id);
    QList<MenuItem> l;
    if (!c) return l;
    const auto item = [&](const char *text, std::function<void()> run, const char *hint = nullptr) { MenuItem m; m.text = tx(text); m.enabled = bool(run); if (hint) m.hint = tx(hint); m.run = std::move(run); l << m; };
    l << readItem() << MenuItem::separator();
    item("cue.edit", [this, id] { editOnVideo(id); });
    l << whoItem() << MenuItem::separator();
    item("cue.look.copy", [this, id] { copyLook(id); });
    item("cue.look.paste", m_lookCopied ? std::function<void()>([this] { pasteLook(); }) : nullptr);
    l << MenuItem::separator();
    l << formItem(id);
    l << bindMenu();
    l << MenuItem::separator();
    if (const QString s = QString::fromStdString(c->original).trimmed(); !s.isEmpty()) item("cue.original.copy", [this, s] { QApplication::clipboard()->setText(s); m_hint->flash(tx("cue.original.copied")); });
    item("menu.duplicate", [this] { copyAbove(); });
    item("menu.delete", [this] { m_timeline->erasePicked(); });
    l.last().right = m_commands.key(QStringLiteral("delete"));
    return l;
}

bool MainWindow::menuCaption(const QPointF &px, const QPoint &global) {
    const auto [id, hit] = captionAt(px);
    if (!id) return false;
    if (hit.what == letters::CaptionHit::Pin) {    // точка на добавленной линии — убрать линию
        changeForm([this, cue = id, pin = hit.corner](core::Project &p) { return p.get<core::Clip>(cue) ? letters::dropPictureLine(p, cue, m_player->place(), pin) : letters::dropLine(p, cue, m_player->place(), pin); }, "step.form.mesh", "form.point.no");
        return true;
    }
    if (m_player->playing()) m_player->pause();
    finishText(true);
    if (!m_timeline->picked().contains(id)) m_timeline->setPicked(m_timeline->unit(id));      // внутри выделения оно остаётся
    auto *m = new Menu(this);
    m->setAttribute(Qt::WA_DeleteOnClose);
    QList<MenuItem> l = captionMenu(id);
    if (hit.what == letters::CaptionHit::Leaf) { if (!l.isEmpty()) l.prepend(MenuItem::separator()); l.prepend(pointItem(px)); }
    if (l.isEmpty()) { delete m; return true; }        // у картинки своё меню — на «Видео и картинках»
    m->set(l);
    m->popupAt(global);
    return true;
}
