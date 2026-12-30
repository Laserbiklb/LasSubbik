// Окно программы и вкладка «Оформление»: карандаш и ластик на видео, рисунки и водяной знак мышью, обложка.
#include "burnwindow.h"
#include "captiondrag.h"
#include "captionwork.h"
#include "coverwindow.h"
#include "decortab.h"
#include "picturelook.h"
#include "mainwindow.h"
#include "montage.h"
#include "markplace.h"
#include "penbar.h"
#include "pick.h"
#include "settingspages.h"
#include "still.h"
#include "tracks.h"
#include <QFileDialog>
#include <QStandardPaths>
#include <cmath>
#include <QApplication>
#include <QLineEdit>

namespace {
constexpr double kReach = 9, kPad = 5;
core::FrameBox boxOf(const core::InkBox &b) {
    core::FrameBox r;
    const double x[4] = {b.left, b.right, b.right, b.left}, y[4] = {b.top, b.top, b.bottom, b.bottom};
    for (int i = 0; i < 4; ++i) { r.x[i] = x[i]; r.y[i] = y[i]; }
    r.cx = (b.left + b.right) / 2;
    r.cy = (b.top + b.bottom) / 2;
    r.w = b.right - b.left;
    r.h = b.bottom - b.top;
    return r;
}
}  // namespace

void MainWindow::makeDecor() {
    m_decor = new DecorTab(*m_left, *m_right, m_settings, this);
    const auto refuse = [this] { return m_voice->refuse(); };
    const auto edit = [this](core::Project p, const QString &title, const QString &merge) { if (!m_workspace->edit(std::move(p), title, merge)) { m_player->showLive(m_workspace->project(), m_player->cursor()); showDecor(); } };
    m_decor->refuse = refuse;
    m_decor->onEdit = edit;
    m_decor->onLive = [this](const core::Project &p) { m_player->showLive(p, m_player->cursor()); showGrips(p); };
    m_decor->say = [this](const QString &title, const QString &text) { m_messages->show(core::MessageKind::Info, title, text); };
    m_decor->onBind = [this](const char *title, const std::function<void(core::Project &)> &f, const char *said) { editBind(title, f, said); };
    m_decor->onPick = [this](const core::Id &id) {
        m_timeline->setPicked(id ? m_timeline->unit(id) : core::Picked{});
        // Как в «Чистке кадра»: выбранное видно сразу
        if (const auto x = id ? core::pieceOf(m_workspace->project(), id) : std::nullopt; x && !m_player->playing() && (m_player->place() < x->start || m_player->place() >= x->end)) m_player->go(x->start, false);
    };
    m_decor->onPicture = [this] { importFiles(pickPictures()); };
    m_decor->drawingNow = [this] { return m_pencil; };
    m_decor->onPencil = [this] { m_commands.trigger(QStringLiteral("pencil")); };
    m_pro->pictures->onDemo = [this](const core::Project &p, letters::Demo d) {
        if (m_player->playing()) return;
        double length = 0;
        for (const core::Id &id : d.clips) if (const auto c = p.get<core::Clip>(id); c && m_player->place() >= c->start && m_player->place() < c->start + c->length) length = std::max(length, core::demoLength(*c, core::lookOf(*c), d.parts, d.still));
        if (length <= 0) return m_hint->flash(tx("appear.no.picture"));
        m_player->playDemo(d, length);
    };
    m_pro->pictures->onCut = [this] { cutBack(); };
    m_pro->pictures->cutting = [this] { return m_cutting; };
    m_timeline->cutBack = [this] { return cutItem(); };
    connect(qApp, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState s) { if (s == Qt::ApplicationActive) checkCuts(); checkFiles(); });      // уходя — запомнить, вернувшись — сравнить
    m_decor->onWhat = [this] { showGrips(m_workspace->project()); showHint(); };
    m_decor->onMenu = [this](const core::Id &id, const QPoint &at) {
        if (!m_timeline->picked().contains(id)) m_timeline->setPicked(m_timeline->unit(id));
        inkMenu(id, at);
    };
    // ---- водяной знак
    m_decor->onMarkTurn = [this, edit](bool on) {
        if (m_voice->refuse()) return showDecor();
        core::Project p = m_workspace->project();
        if (const auto lane = p.get<core::Track>(core::kMarkTrack); lane && lane->locked) return showDecor();       // заперта
        core::turnMark(p, on);
        edit(std::move(p), tx(on ? "step.mark.on" : "step.mark.off"), {});
        if (on && core::markOf(m_workspace->project()).text.empty()) m_decor->mark()->focusText();
    };
    MarkTab *k = m_decor->mark();
    k->onMark = [this, edit](core::WaterMark m, const QString &title, const QString &merge) {
        core::Project p = m_workspace->project();
        const core::WaterMark was = core::markOf(p);
        core::setMark(p, m);
        if (!was.on && was.text.empty() && !m.text.empty()) core::turnMark(p, true);        // вписали текст — знак и нужен
        edit(std::move(p), title, merge);
    };
    k->onMarkLive = [this](const core::WaterMark &m) {
        m_decor->fillMark(m);
        core::Project p = m_workspace->project();
        core::setMark(p, m);
        m_player->showLive(p, m_player->cursor());
        showGrips(p);
    };
    k->where = [this] { return core::KeyPlace{m_player->place(), false}; };
    k->onHint = m_look->onHint;
    k->onDemo = [this](const core::Project &stage, letters::Demo d) {
        if (m_player->playing()) return;
        core::WaterMark m = core::markFrom(stage, core::markOf(m_workspace->project()));
        const auto s = m.seen() ? letters::markAt(m_workspace->project(), m, m_player->place(), m_player->end(), *letters::systemFonts()) : std::nullopt;
        if (!s) return m_hint->flash(tx("appear.no.mark"));
        d.mark = true;
        m_player->playDemo(d, letters::demoLength(*s, d));
    };
    k->onDemoEnd = m_look->onDemoEnd;
    // ---- обложка
    m_decor->onCoverTurn = [this, edit](bool on) {
        if (m_voice->refuse()) return showDecor();
        core::Project p = m_workspace->project();
        core::Cover c = core::coverOf(p);
        c.on = on;
        core::setCover(p, c);
        edit(std::move(p), tx(on ? "step.cover.on" : "step.cover.off"), {});
    };
    m_decor->onFrame = [this] { coverFrame(false); };
    m_decor->onChat = [this] { coverFrame(true); };
    m_decor->onOwn = [this] { coverOwn(); };
    pickPictures = [this] {
        QString folder = m_settings.value(QStringLiteral("importFolder")).toString();
        if (folder.isEmpty() || !QFileInfo(folder).isDir()) folder = QStandardPaths::writableLocation(QStandardPaths::PicturesLocation);
        const QStringList r = QFileDialog::getOpenFileNames(this, tx("import.title"), folder, fileimport::imageFilter());
        if (!r.isEmpty()) m_settings.set(QStringLiteral("importFolder"), QFileInfo(r[0]).path());
        return r;
    };
    pickCover = [this] {
        const auto m = m_workspace->project().get<core::Media>(core::coverOf(m_workspace->project()).media);
        const QString from = m ? QFileInfo(QString::fromStdWString(core::realPath(m->path).wstring())).path() : m_workspace->session().file().empty() ? QStandardPaths::writableLocation(QStandardPaths::PicturesLocation) : QString::fromStdWString(m_workspace->session().file().parent_path().wstring());
        return QFileDialog::getOpenFileName(this, tx("cover.pick.title"), from, tx("import.filter.image") + QStringLiteral(" (*.png *.jpg *.jpeg *.webp *.bmp *.tif *.tiff);;") + tx("import.filter.any") + QStringLiteral(" (*)"));
    };
    // ---- карандаш
    m_penBar = new PenBar(m_settings, m_timeline->strip());
    m_timeline->strip()->setPenBar(m_penBar);
    m_penBar->canErase = [this] {
        if (core::anyDrawing(m_workspace->project())) return true;
        m_messages->show(core::MessageKind::Info, tx("pen.nothing"));
        return false;
    };
    m_penBar->onChange = [this] { m_ink.reset(); m_ring.reset(); m_player->showLive(m_workspace->project(), m_player->cursor()); showGrips(m_workspace->project()); showHint(); if (m_pencil) m_hint->flash(penHint(), 0); };
    m_penBar->onHint = m_look->onHint;
    m_penBar->onBin = [this, edit] {
        if (m_voice->refuse()) return;
        core::Project p = m_workspace->project();
        if (const core::Id id = core::currentDrawing(p, m_timeline->taken(), m_player->place())) { p.erase<core::Drawing>(id); edit(std::move(p), tx("step.draw.drop"), {}); }
    };
    connect(m_player, &Player::stateChanged, this, [this] { if (m_player->playing()) setPencil(false); });      // рисуют на паузе
    connect(m_player, &Player::moved, this, [this] {
        if (previewFull() || m_player->showing()) return;
        if (m_pencil) { showBin(); showHint(); }
        if (m_tab == Tab::Decor && !m_press && !m_ink && !m_shift && !m_markPress) { m_decor->setTime(m_player->place()); showGrips(m_workspace->project()); }
    });
    showDecor();
}

void MainWindow::showDecor() {
    if (!m_decor) return;
    if (m_tab == Tab::Decor) {
        m_decor->show(m_workspace->project(), m_timeline->picked(), m_timeline->taken(), m_player->place());
        m_pro->show(m_workspace->project(), m_timeline->picked(), m_player->place());
    }
    if (m_pencil) {
        if (m_player->empty() || m_player->recording()) setPencil(false);
        showBin();
        if (m_penBar->eraser() && !core::anyDrawing(m_workspace->project())) m_penBar->setEraser(false);
    }
}

// ---------------------------------------------------------------- карандаш

void MainWindow::showBin() { m_penBar->setBin(bool(core::currentDrawing(m_workspace->project(), m_timeline->taken(), m_player->place()))); }

void MainWindow::setPencil(bool on) {
    if (on == m_pencil || !m_penBar) return;
    if (on) {
        if (m_voice->refuse()) return;
        if (m_player->empty()) { m_messages->show(core::MessageKind::Info, tx("pen.no.video")); return; }
        if (m_burn) m_burn->close();               // иначе мышь на видео забирает оно
        stopFrameBox();
        m_player->pause();
        finishText(true);
        setForming({}, Forming::None);
        if (m_take) stopTake();
        cancelFrame();
        setMaskDraw({});
        setMaskPen(CleanTab::Pen::None);
        setMaskPull(CleanTab::Pull::None);
        m_captionOver = {};
        m_timeline->setTool(TimelinePanel::Tool::Cursor);
    }
    m_pencil = on;
    if (m_ink) { m_ink.reset(); m_player->showLive(m_workspace->project(), m_player->cursor()); }
    m_ring.reset();
    if (!on) m_penBar->setEraser(false);
    m_timeline->strip()->setPencil(on);
    m_decor->setPencil(on);
    if (on) { showBin(); m_preview->setFocus(); m_preview->setCursor(Qt::CrossCursor); } else m_preview->unsetCursor();
    showGrips(m_workspace->project());
    showHint();
}

QString MainWindow::penHint() const {
    static constexpr const char *hints[] = {"pen.hint.free", "pen.hint.rect", "pen.hint.oval", "pen.hint.line", "pen.hint.arrow"};
    if (m_penBar->eraser()) return tx("pen.hint.eraser");
    return tx(hints[int(m_penBar->pen())]);
}

// Точка кадра в долях, как хранятся штрихи; нажим — у пера планшета
core::Dot MainWindow::dotAt(const QPointF &px) const {
    const core::Rect f = m_player->frameRect();
    return {(px.x() - f.x) / std::max(1, f.w), (px.y() - f.y) / std::max(1, f.h), m_player->pressure()};
}

bool MainWindow::pressInk(const QPointF &px, Qt::KeyboardModifiers k) {
    const core::Dot d = dotAt(px);
    const QSize s = m_player->pixels();
    if (d.x < 0 || d.x > 1 || d.y < 0 || d.y > 1 || px.x() < 0 || px.y() < 0 || px.x() >= s.width() || px.y() >= s.height()) { setPencil(false); return true; }
    if (m_voice->refuse()) return true;
    InkPress i;
    i.now = m_workspace->project();
    i.from = i.last = d;
    i.stroke = core::strokeOf(m_penBar->style(), d);
    m_ink = std::move(i);
    pullInk(px, k);
    return true;
}

void MainWindow::pullInk(const QPointF &px, Qt::KeyboardModifiers k) {
    if (!m_ink) return;
    InkPress &i = *m_ink;
    const core::Dot d = dotAt(px);
    const core::Project &base = m_workspace->project();
    const std::int64_t at = m_player->place();
    if (m_penBar->eraser()) {
        // Мышь скачет через десятки точек: стирается весь путь, а не только места, где её заметили
        const core::Canvas c(base);
        const double radius = core::eraserRadius(m_penBar->style().width), dx = (d.x - i.last.x) * c.aspect(), dy = d.y - i.last.y;
        const int n = std::clamp(int(std::ceil(std::hypot(dx, dy) / std::max(1e-4, c.high(radius) / 2))), 1, 400);
        for (int j = 1; j <= n; ++j) i.changed = core::eraseAt(i.now, i.last.x + (d.x - i.last.x) * j / n, i.last.y + (d.y - i.last.y) * j / n, radius, at) || i.changed;
        i.last = d;
        m_ring = QPointF(d.x, d.y);
        if (i.changed) m_player->showLive(i.now, m_player->cursor());
        return showGrips(i.now);
    }
    core::Strokes add;
    if (m_penBar->pen() == core::Pen::Free) {
        core::addDot(i.stroke, d);
        add = {i.stroke};
    } else add = core::figure(m_penBar->pen(), i.from, d, k & Qt::ShiftModifier, m_penBar->style(), core::Canvas(base));
    i.now = base;
    i.put = core::addStrokes(i.now, add, m_timeline->taken(), at, core::Names{.drawings = tx("track.drawings").toStdString()}, tx("decor.drawing").toStdString());
    i.changed = !add.empty();
    m_player->showLive(i.now, m_player->cursor());
}

void MainWindow::dropInk(const QPointF &) {
    auto i = std::exchange(m_ink, {});
    if (!i) return;
    if (!i->changed) { m_player->showLive(m_workspace->project(), m_player->cursor()); return; }
    const bool eraser = m_penBar->eraser();
    if (!m_workspace->edit(std::move(i->now), tx(eraser ? "step.eraser" : m_penBar->pen() == core::Pen::Free ? "step.stroke" : "step.figure"))) { m_player->showLive(m_workspace->project(), m_player->cursor()); return; }
    if (eraser) return;
    m_timeline->setPicked({i->put.drawing});
    if (i->put.made) m_hint->flash(tx("pen.made"), 6000);
}

void MainWindow::overInk(const QPointF &px) {
    if (!m_penBar->eraser()) { if (m_ring) { m_ring.reset(); showGrips(m_workspace->project()); } return; }
    const core::Dot d = dotAt(px);
    m_ring = QPointF(d.x, d.y);
    showGrips(m_workspace->project());
}

// ---------------------------------------------------------------- рисунок и знак без карандаша

// Где берут рисунки: «Оформление» и «Профи»
bool MainWindow::inkTab() const { return m_tab == Tab::Decor && !previewFull() && !m_player->empty() && !m_player->recording(); }

QPointF MainWindow::inFrame(const QPointF &px) const {
    const core::Rect f = m_player->frameRect();
    const auto s = m_workspace->project().settings();
    return {(px.x() - f.x) * s->width / std::max(1, f.w), (px.y() - f.y) * s->height / std::max(1, f.h)};
}

// Рисунок под мышью. Клип, что выше него, забирает мышь себе, если рисунок не выделен
core::InkHit MainWindow::inkAt(const QPointF &px) {
    if (!inkTab()) return {};
    const core::Project &p = m_workspace->project();
    const core::Rect f = m_player->frameRect();
    const double dot = double(p.settings()->width) / std::max(1, f.w);       // точек кадра в точке экрана
    const QPointF q = inFrame(px);
    const core::InkHit h = core::hitDrawing(p, m_timeline->picked(), m_timeline->taken(), m_player->place(), q.x(), q.y(), std::max(core::Canvas(p).dots(12), 8 * m_preview->devicePixelRatioF() * dot));
    if (!h.drawing || m_timeline->picked().contains(h.drawing)) return h;
    const core::Id clip = clipUnder(px);
    const auto c = clip ? p.get<core::Clip>(clip) : nullptr;
    if (!c) return h;
    return p.get<core::Track>(c->track)->order < p.get<core::Track>(p.get<core::Drawing>(h.drawing)->track)->order ? core::InkHit{} : h;
}

std::optional<letters::Shown> MainWindow::markShown(const core::Project &p) {
    if (!m_decor || m_tab != Tab::Decor || previewFull() || m_player->empty() || m_player->recording()) return {};
    const core::WaterMark m = core::markOf(p);
    auto s = m.seen() ? letters::markAt(p, m, m_player->place(), m_player->end(), *letters::systemFonts()) : std::nullopt;
    if (s && core::markRides(p, m, m_player->place())) s->ride = core::rideNow(p, m.bind, m_player->place());
    return s && s->ride && s->ride->flat() ? std::nullopt : s;
}

letters::CaptionHit MainWindow::markHit(const QPointF &px) {
    using H = letters::CaptionHit;
    const core::Project &p = m_workspace->project();
    const auto s = markShown(p);
    if (!s) return {};
    if (const auto lane = p.get<core::Track>(core::kMarkTrack); lane && lane->locked) return {};        // заперт — мышью не сдвинуть
    if (m_forming != Forming::None && m_formed == core::kMark) return formHit(p, px).value_or(H{});
    const double k = m_preview->devicePixelRatioF();
    const QSize z = m_player->pixels();
    const auto b = core::boxInView(captionBox(p, *s), *p.settings(), m_player->frameRect(), z.width(), z.height(), engine::PreviewScene::kGripInset * k);
    const auto sides = core::boxInView(captionBox(p, *s), *p.settings(), m_player->frameRect(), z.width(), z.height(), core::kFree);
    H h = letters::captionHit(b, z.width(), z.height(), px.x(), px.y(), kReach * k, engine::PreviewScene::kTurnFar * k, &sides);
    if (h.what == H::Side) h = {H::Body, -1};                  // стороны у знака не тянут
    if (core::markOf(p).corners && h.what == H::Turn) h = {};
    if (m_decor->what() != DecorTab::What::Mark && !m_markOver && h.what != H::Body) h = {};   // рамки ещё не видно
    return h;
}

void MainWindow::decorGrips(const core::Project &p, std::optional<engine::PreviewScene::Grips> &g) {
    if (!m_decor) return;
    engine::PreviewScene::Grips own{{}, *p.settings(), {}, {}};
    own.handles = false;
    bool any = false;
    if (inkTab() && !m_pencil) for (const auto &d : core::drawingsAt(p, m_player->place())) if (m_timeline->picked().contains(d->id) && !p.get<core::Track>(d->track)->locked && d->strokes && !d->strokes->empty()) {
        own.squares.push_back(boxOf(core::shownInk(p, *d, m_player->place())));
        any = true;
    }
    if (!m_pencil && (m_decor->what() == DecorTab::What::Mark || m_markOver || m_markPress)) if (const auto s = markShown(p)) {
        if (m_forming != Forming::None && m_formed == core::kMark) {     // лист виден всё время
            g.reset();
            formGrips(p, own);
            any = true;
        } else if (!g || m_markPress) {
            own.box = captionBox(p, *s);
            own.handles = own.free = any = true;
            if (m_markPress && m_markPress->drag) { own.lineX = m_markPress->drag->lineX(); own.lineY = m_markPress->drag->lineY(); }
        }
    }
    if (m_pencil && m_penBar->eraser() && m_ring) {
        const core::Canvas c(p);
        own.ring = std::array{m_ring->x() * c.w, m_ring->y() * c.h, c.dots(core::eraserRadius(m_penBar->style().width))};
        any = true;
    }
    if (!any) return;
    if (!g) g = own;
    else { g->squares = own.squares; g->ring = own.ring; }
}

bool MainWindow::pressDecor(const QPointF &px, Qt::KeyboardModifiers k) {
    using H = letters::CaptionHit;
    if (const H h = markHit(px); h.what) {
        if (m_player->playing()) m_player->pause();
        if (m_forming == Forming::Mesh && h.shape() && (k & Qt::AltModifier)) {        // новые линии через это место
            const auto form = formOf(m_workspace->project(), core::kMark);
            const QPointF q = inFrame(px);
            const core::Spot own = rideOfCue(m_workspace->project(), core::kMark).back({q.x(), q.y()});
            double u = 0, v = 0;
            const bool on = form && form->at(own.x, own.y, u, v);
            changeForm([&](core::Project &p) { return on && onMark(p, [&](core::Project &stage) { letters::unbend(stage, core::kMark, *letters::systemFonts()); return letters::splitMesh(stage, core::kMark, 0, u, v); }); }, "step.form.mesh", "form.line.no");
            return true;
        }
        m_decor->choose(DecorTab::What::Mark);
        H grab = h;
        const bool still = !core::markOf(m_workspace->project()).corners;
        if (still && h.what == H::Corner && (k & Qt::ControlModifier)) grab.what = H::Lean;           // то же, что у надписи: Ctrl — перспектива, Shift — растянуть
        m_markPress.emplace(MarkPress{px, grab, nullptr, 1, {}});
        m_markPress->shift = still && grab.what == H::Corner && (k & Qt::ShiftModifier);
        showGrips(m_workspace->project());
        return true;
    }
    if (m_formed == core::kMark) setForming({}, Forming::None);                        // нажали мимо листа
    if (const auto b = gripBox(m_workspace->project()); b && gripAt(*b, px).what) if (const auto h = gripAt(*b, px); h.what != core::GripHit::Body) return false;      // ручки картинки главнее
    const core::InkHit h = inkAt(px);
    if (!h.drawing) return false;
    if (m_player->playing()) m_player->pause();
    if (!m_timeline->picked().contains(h.drawing)) m_timeline->setPicked({h.drawing}); else m_timeline->take(h.drawing);
    m_shift.emplace(InkShift{px, h, {}, false});
    showGrips(m_workspace->project());
    return true;
}

bool MainWindow::pullDecor(const QPointF &px, Qt::KeyboardModifiers k) {
    const core::Project &p = m_workspace->project();
    const QPointF q = inFrame(px);
    if (m_shift) {
        const QPointF from = inFrame(m_shift->px);
        if (!m_shift->on) {
            if ((px - m_shift->px).manhattanLength() < 4 * m_preview->devicePixelRatioF()) return true;
            if (m_voice->refuse()) { m_shift.reset(); return true; }
            m_shift->on = true;
        }
        m_shift->now = p;
        // Все выделенные рисунки, что видны
        if (m_shift->hit.corner < 0) core::moveDrawings(m_shift->now, m_timeline->picked(), m_shift->hit.drawing, m_player->place(), from.x(), from.y(), q.x() - from.x(), q.y() - from.y());
        else core::growDrawings(m_shift->now, m_timeline->picked(), m_shift->hit.drawing, m_shift->hit.corner, m_player->place(), from.x(), from.y(), q.x(), q.y());
        m_player->showLive(m_shift->now, m_player->cursor());
        showGrips(m_shift->now);
        return true;
    }
    if (!m_markPress) return false;
    MarkPress &m = *m_markPress;
    using H = letters::CaptionHit;
    const core::WaterMark was = core::markOf(p);
    if (!m.on) {
        if ((px - m.px).manhattanLength() < 4 * m_preview->devicePixelRatioF()) return true;
        if (was.corners && m.hit.what != H::Corner) return true;       // место выбирает программа
        if (m_voice->refuse()) { m_markPress.reset(); return true; }
        const QPointF from = inFrame(m.px);
        if (was.corners) {
            const auto s = markShown(p);
            if (!s) { m_markPress.reset(); return true; }
            const core::FrameBox b = captionBox(p, *s);
            m.middle = {b.cx, b.cy};
            m.far_ = std::max(1., std::hypot(from.x() - b.cx, from.y() - b.cy));
        } else m.drag = std::make_unique<letters::CaptionDrag>(core::markStage(p, was), core::Picked{core::kMark}, core::kMark, m.hit, m.shift, from.x(), from.y(), 0, letters::systemFonts(), false, markShown(p) ? markShown(p)->ride : std::nullopt);
        m.on = true;
    }
    core::WaterMark now = was;
    if (m.drag) now = core::markFrom(m.drag->to({q.x(), q.y(), bool(k & Qt::ShiftModifier) && m.hit.what != H::Corner, optionOn(m_settings, "magnet") != bool(k & Qt::ControlModifier), (k & Qt::ControlModifier) && (k & Qt::AltModifier) && (k & Qt::ShiftModifier)}), was);
    else {
        core::CueStyle n = was.style;
        n.size = std::clamp(std::round(was.style.size * std::hypot(q.x() - m.middle.x(), q.y() - m.middle.y()) / m.far_ * 10) / 10, .1, 2000.);
        now.style = core::dressed(was.style, n);
    }
    m.now = p;
    core::setMark(m.now, now);
    m_player->showLive(m.now, m_player->cursor());
    if (!restPanel()) m_decor->mark()->showMark(m.now);
    showGrips(m.now);
    return true;
}

bool MainWindow::dropDecor() {
    if (auto s = std::exchange(m_shift, {})) {
        if (s->on && !core::same(s->now, m_workspace->project())) {
            if (!m_workspace->edit(std::move(s->now), tx(s->hit.corner < 0 ? "step.draw.move" : "step.draw.size"))) m_player->showLive(m_workspace->project(), m_player->cursor());
        } else if (s->on) m_player->showLive(m_workspace->project(), m_player->cursor());
        showGrips(m_workspace->project());
        return true;
    }
    auto m = std::exchange(m_markPress, {});
    if (!m) return false;
    using H = letters::CaptionHit;
    if (m->on && !(core::markOf(m->now) == core::markOf(m_workspace->project()))) {
        if (!m_workspace->edit(std::move(m->now), tx(m->hit.what == H::Lean ? "step.form.corners" : m->hit.shape() ? "step.form.mesh" : m->hit.what == H::Corner ? "step.mark.size" : m->hit.what == H::Turn ? "step.mark.turn" : "step.mark.place"))) m_player->showLive(m_workspace->project(), m_player->cursor());
    }
    showDecor();
    showGrips(m_workspace->project());
    return true;
}

bool MainWindow::cancelDecor() {
    const bool on = m_ink || (m_shift && m_shift->on) || (m_markPress && m_markPress->on);
    m_ink.reset();
    m_shift.reset();
    m_markPress.reset();
    if (!on) return false;
    m_player->showLive(m_workspace->project(), m_player->cursor());
    showDecor();
    showGrips(m_workspace->project());
    return true;
}

std::optional<QCursor> MainWindow::overDecor(const QPointF &px, Qt::KeyboardModifiers k) {
    using H = letters::CaptionHit;
    const H h = markHit(px);
    if (bool(h.what) != m_markOver) { m_markOver = h.what; showGrips(m_workspace->project()); }
    if (h.what == H::Turn) return turnCursor();
    if (h.what == H::Lean || h.what == H::Pin || (h.what == H::Corner && (k & Qt::ControlModifier) && !core::markOf(m_workspace->project()).corners)) return QCursor(Qt::CrossCursor);
    if (h.what == H::Leaf) return QCursor(Qt::SizeAllCursor);
    if (h.what == H::Body) return core::markOf(m_workspace->project()).corners ? QCursor(Qt::ArrowCursor) : QCursor(Qt::SizeAllCursor);
    if (h.what == H::Corner) {                     // повёрнутый знак — по-своему
        const auto s = markShown(m_workspace->project());
        const core::FrameBox b = s ? captionBox(m_workspace->project(), *s) : core::FrameBox();
        const core::Way w = core::cornerWay({b.x[0], b.x[1], b.x[2], b.x[3]}, {b.y[0], b.y[1], b.y[2], b.y[3]}, h.corner);
        return wayCursor(w.x, w.y);
    }
    const core::InkHit i = inkAt(px);
    if (!i.drawing) return {};
    return i.corner < 0 ? QCursor(Qt::SizeAllCursor) : QCursor(i.corner == 0 || i.corner == 3 ? Qt::SizeFDiagCursor : Qt::SizeBDiagCursor);
}

bool MainWindow::menuDecor(const QPointF &px, const QPoint &global) {
    if (!inkTab()) return false;
    if (const letters::CaptionHit h = markHit(px); h.what && !core::markOf(m_workspace->project()).corners) {
        if (h.what == letters::CaptionHit::Pin) {              // точка на добавленной линии — убрать линию
            changeForm([pin = h.corner](core::Project &p) { return onMark(p, [&](core::Project &stage) { return letters::dropLine(stage, core::kMark, 0, pin); }); }, "step.form.mesh", "form.point.no");
            return true;
        }
        if (m_player->playing()) m_player->pause();
        m_decor->choose(DecorTab::What::Mark);
        markMenu(global);
        return true;
    }
    core::Id id = inkAt(px).drawing;
    if (!id && m_tab == Tab::Decor) id = clipUnder(px);
    if (!id) return false;
    if (!m_timeline->picked().contains(id)) m_timeline->setPicked(m_timeline->unit(id));
    inkMenu(id, global);
    return true;
}

// Глава «Рисунки, картинки, оформление», «Водяной знак на видео»
void MainWindow::markMenu(const QPoint &global) {
    auto *m = new Menu(this);
    m->setAttribute(Qt::WA_DeleteOnClose);
    QList<MenuItem> l{readItem(), MenuItem::separator()};
    const auto add = [&](const char *text, bool on, bool can, std::function<void()> run) { MenuItem i; i.text = tx(text); i.checked = on; i.enabled = can; i.run = std::move(run); l << i; };
    const auto mode = [&](const char *text, Forming what) { const bool on = m_forming == what && m_formed == core::kMark; add(text, on, true, [this, what, on] { setForming(on ? core::Id() : core::kMark, on ? Forming::None : what); }); };
    const auto off = [&](const char *title, bool mesh, bool can) { add(title, false, can, [this, title, mesh] { changeForm([mesh](core::Project &p) { return straighten(p, core::kMark, mesh); }, title); }); };
    mode("form.corners.pull", Forming::Corners);
    off("step.form.corners.off", false, leans(m_workspace->project(), core::kMark));
    mode("form.mesh.pull", Forming::Mesh);
    off("step.form.mesh.off", true, bent(m_workspace->project(), core::kMark));
    m->set(l);
    m->popupAt(global);
}

void MainWindow::inkMenu(const core::Id &hit, const QPoint &global) {
    auto *m = new Menu(this);
    m->setAttribute(Qt::WA_DeleteOnClose);
    // Что выделено: у видео копия ставится на свою дорожку, а «на весь ролик» — только картинка и рисунок. Заперто — выделять нечего
    bool video = false, still = false;
    for (const core::Id &k : m_timeline->picked()) {
        const auto c = m_workspace->project().get<core::Clip>(k);
        const auto t = c ? m_workspace->project().get<core::Track>(c->track) : nullptr;
        video = video || (t && t->type == int(core::TrackType::Video));
        still = still || m_workspace->project().get<core::Drawing>(k) || (t && t->type == int(core::TrackType::Image));
    }
    MenuItem twice, drop;
    twice.text = tx("menu.duplicate");
    twice.run = [this, video] { if (video) m_timeline->duplicateMarked(); else copyAbove(); };
    twice.enabled = drop.enabled = video || still;
    drop.text = tx("menu.delete");
    drop.right = m_commands.key(QStringLiteral("delete"));
    drop.run = [this] { m_timeline->erasePicked(); };
    QList<MenuItem> l{readItem(), MenuItem::separator(), bindMenu(), twice};
    if (cutCan() != CutCan::No) l << cutItem();
    core::Id picture;
    const auto image = [this](const core::Id &k) { const auto c = m_workspace->project().get<core::Clip>(k); const auto t = c ? m_workspace->project().get<core::Track>(c->track) : nullptr; return t && t->type == int(core::TrackType::Image); };
    if (m_timeline->picked().contains(hit) && image(hit)) picture = hit;          // по какой щёлкнули, у той и берётся вид
    else for (const core::Id &k : m_timeline->picked()) if (image(k)) picture = k;
    if (picture) {
        MenuItem copy, paste;
        copy.text = tx("cue.look.copy");
        copy.run = [this, picture] { copyLook(picture); };
        paste.text = tx("cue.look.paste");
        paste.enabled = m_lookCopied.has_value();
        paste.run = [this] { pasteLook(); };
        l << MenuItem::separator() << copy << paste << MenuItem::separator();
        if (m_timeline->picked().size() == 1) l << formItem(picture);
    }
    MenuItem film;
    film.text = tx("film.whole");
    film.run = [this] {
        if (m_voice->refuse()) return;
        core::Project p = m_workspace->project();
        const core::Names names{.image = tx("track.images").toStdString(), .drawings = tx("track.drawings").toStdString()};
        bool any = false;
        for (const core::Id &id : m_timeline->picked()) {
            const auto c = p.get<core::Clip>(id);
            const auto t = c ? p.get<core::Track>(c->track) : nullptr;
            if (p.get<core::Drawing>(id) || (t && t->type == int(core::TrackType::Image))) any = core::wholeFilm(p, id, names) || any;
        }
        if (any) m_workspace->edit(std::move(p), tx("film.whole"));
    };
    if (still) l << film;
    // Как встала при добавлении: по центру и не крупнее, чем есть
    const core::Project &now = m_workspace->project();
    std::vector<core::Id> pictures;
    for (const core::Id &id : m_timeline->picked()) if (const auto c = now.get<core::Clip>(id)) if (const auto t = now.get<core::Track>(c->track); t && t->type == int(core::TrackType::Image) && !t->locked) pictures.push_back(id);
    if (!pictures.empty()) {
        MenuItem home;
        home.text = tx("picture.home");
        home.run = [this, pictures] {
            if (m_voice->refuse()) return;
            core::Project p = m_workspace->project();
            for (const core::Id &id : pictures) for (const auto &[row, v] : {std::pair<const char *, core::Value>{"place", {{0, 0}, {}}}, {"turn", {{0}, {}}}, {"size", {{.5}, {}}}}) core::changePlace(p, id, row, v, m_player->place(), m_autokey);
            m_workspace->edit(std::move(p), tx("picture.home"));
        };
        l << home;
    }
    m->set(l << MenuItem::separator() << drop);
    m->popupAt(global);
}

// Alt + стрелки
bool MainWindow::nudgeInk(int dx, int dy, bool repeat) {
    if (!inkTab() || m_pencil) return false;
    core::Project p = m_workspace->project();
    const core::Canvas c(p);
    const bool any = core::moveDrawings(p, m_timeline->picked(), {}, m_player->place(), 0, 0, c.dots(dx), c.dots(dy));
    if (!any || m_voice->refuse()) return any;
    if (bool pictures = true; m_tab == Tab::Decor && !previewFull()) shiftClips(p, dx, dy, pictures);      // выделены и картинки — едут вместе
    if (m_player->playing()) m_player->pause();
    if (!repeat) ++m_nudge;
    m_workspace->edit(std::move(p), tx("step.draw.move"), QStringLiteral("nudge ink %1").arg(m_nudge));
    return true;
}

// ---------------------------------------------------------------- обложка

void MainWindow::coverFrame(bool chat) {
    if (m_coverBusy || m_voice->refuse()) return;
    if (const QString why = takeBlocked(); !why.isEmpty()) { m_messages->show(core::MessageKind::Info, why, tx("frame.blocked.text")); return; }
    const core::Project project = m_workspace->project();
    m_player->pause();
    const std::int64_t at = m_player->place();
    const auto layers = core::layersAt(project, at);
    if (std::none_of(layers.begin(), layers.end(), [&](const auto &l) { const auto t = project.get<core::Track>(l.clip->track); return t && t->type == int(core::TrackType::Video); })) {
        m_messages->show(core::MessageKind::Info, tx("cover.no.video"), tx("cover.no.video.text"));
        return;
    }
    if (needEraser(project, at, at + 1, {tx("cover.frame.again"), [this, chat] { coverFrame(chat); }})) return;
    m_coverBusy = true;
    if (!m_frames) m_frames = std::make_unique<player::Still>(m_player->stage().indexes(), [this]() -> std::optional<LUID> { const auto *b = m_player->stage().baker(); return b ? b->card() : std::nullopt; });
    player::Still::Shot s;
    s.project = project;
    s.version = ++m_framesOf;
    s.time = at;
    s.width = project.settings()->width;
    s.height = project.settings()->height;
    s.captions = s.mark = !chat;
    s.film = core::eraseWork(project, at, at + 1) > 0;     // стёртое место ждём готовым
    m_frames->ask(std::move(s), [this, chat, id = m_workspace->session().opened()](int w, int h, std::vector<std::uint32_t> dots) {
        QImage i;
        if (w > 0) i = QImage(reinterpret_cast<const uchar *>(dots.data()), w, h, w * 4, QImage::Format_RGB32).copy();
        QMetaObject::invokeMethod(this, [this, chat, id, i] {
            m_coverBusy = false;
            if (!(m_workspace->session().opened() == id)) return;
            if (i.isNull()) { m_messages->show(core::MessageKind::Error, tx("cover.failed"), tx("cover.failed.text")); return; }
            if (chat) return openChat(i);
            saveCover(i, "cover_frame", false, [this](bool good) { if (good) m_hint->flash(tx("cover.taken")); else m_messages->show(core::MessageKind::Error, tx("cover.failed"), tx("cover.failed.text")); });
        }, Qt::QueuedConnection);
    });
}

// Проект сохранён — кадр под курсором ложится на его карточку. Пусто под курсором — первый кадр ролика
void MainWindow::cardFrame() {
    if (m_player->playing()) return;                       // просмотру не мешаем: останется прежний
    const core::Project p = m_workspace->whole();
    const QString file = m_workspace->frameFile(QString::fromStdWString(m_workspace->session().file().wstring()));
    std::int64_t at = m_workspace->project().at ? 0 : m_player->place();
    if (core::layersAt(p, at).empty()) {
        at = -1;
        p.each<core::Clip>([&](const core::Clip &c) { if (const auto t = p.get<core::Track>(c.track); t && t->visible && t->type != int(core::TrackType::Audio) && (at < 0 || c.start < at)) at = c.start; });
        if (at < 0) { QFile::remove(file); return; }
    }
    if (!m_cardShot) m_cardShot = std::make_unique<player::Still>(m_player->stage().indexes(), [this]() -> std::optional<LUID> { const auto *b = m_player->stage().baker(); return b ? b->card() : std::nullopt; });
    // Место на карточке — 214×122; вдвое больше, чтобы было чётко и на крупном масштабе
    const double wide = p.settings()->width, high = p.settings()->height, k = std::max(428 / wide, 244 / high);
    player::Still::Shot s;
    s.project = p;
    s.version = ++m_cardOf;
    s.time = at;
    s.width = int(std::lround(wide * k));
    s.height = int(std::lround(high * k));
    s.captions = s.mark = true;
    m_cardShot->ask(std::move(s), [this, file, of = m_cardOf](int w, int h, std::vector<std::uint32_t> dots) {
        if (w > 0) {
            QDir().mkpath(QFileInfo(file).path());
            QImage(reinterpret_cast<const uchar *>(dots.data()), w, h, w * 4, QImage::Format_RGB32).save(file, "JPG", 88);
        }
        QMetaObject::invokeMethod(this, [this, of] {
            if (of == m_cardOf) m_cardShot->rest();        // видеопамять — тем, кто работает
            if (!m_workspace->hasProject()) m_workspace->refreshStart();
        }, Qt::QueuedConnection);
    });
}

void MainWindow::openChat(const QImage &frame) {
    if (m_chat) return;
    const auto s = m_workspace->project().settings();
    m_chat = new CoverWindow(this, frame, CoverWindow::prompt(PromptsPage::prompt(m_settings, 1), s->width, s->height));
    m_chat->setAttribute(Qt::WA_DeleteOnClose);
    m_chat->onSite = [this] { if (openUrl) openUrl(QStringLiteral("https://chatgpt.com/")); };
    m_chat->onPaste = [this](const QImage &i, std::function<void(bool)> done) {
        saveCover(i, "cover_gpt", true, [this, done = std::move(done)](bool good) { if (good) m_hint->flash(tx("cover.drawn")); done(good); });
    };
    m_chat->ask();
}

// Картинка — файлом в папку данных проекта, оттуда — в обложку
void MainWindow::saveCover(const QImage &image, const std::string &name, bool own, std::function<void(bool)> done) {
    core::Session &s = m_workspace->session();
    if (s.saving()) { m_workspace->whenIdle([this, image, name, own, done] { saveCover(image, name, own, done); }); return; }      // папка как раз может переезжать
    struct Got { std::string name; core::Media media; bool good = false; };
    auto got = std::make_shared<Got>();
    report::background(this, [got, image, name, data = s.dataFolder(), id = s.id(), saved = !s.file().empty()] {
        std::error_code ec;
        core::fs::create_directories(data, ec);
        if (saved) core::markDataFolder(data, id);
        got->name = core::freeCover(data, name);
        const core::fs::path file = data / core::fromUtf8(got->name);
        if (!image.convertToFormat(QImage::Format_RGB32).save(QString::fromStdWString(file.wstring()), "PNG")) { core::fs::remove(file, ec); return; }
        const fileimport::Probed p = fileimport::probe(QString::fromStdWString(file.wstring()));
        got->media = p.file.media;
        got->media.path = core::dataName(got->name);
        got->good = p.fail == media::Fail::None && got->media.type == int(core::MediaType::Image);
    }, [this, got, own, done, id = s.opened(), data = s.dataFolder()] {
        if (!(m_workspace->session().opened() == id) || !got->good || m_workspace->session().dataFolder() != data) return done(false);
        m_voice->later([this, got, own, done] {
            core::Project p = m_workspace->project();
            core::putCover(p, got->media, own);
            done(m_workspace->edit(std::move(p), tx("step.cover")));
        });
    });
}

void MainWindow::coverOwn() {
    const QString file = pickCover();
    if (file.isEmpty()) return;
    auto got = std::make_shared<fileimport::Probed>();
    report::background(this, [got, file] { *got = fileimport::probe(file); }, [this, got, file, id = m_workspace->session().opened()] {
        if (!(m_workspace->session().opened() == id)) return;
        if (got->fail != media::Fail::None || got->file.media.type != int(core::MediaType::Image)) {
            m_messages->show(core::MessageKind::Error, tx("missing.wrong").arg(QFileInfo(file).fileName()), got->fail != media::Fail::None ? fileimport::reason(*got) : tx("cover.wrong"));
            return;
        }
        m_voice->later([this, got] {
            core::Project p = m_workspace->project();
            core::putCover(p, got->file.media, true);
            m_workspace->edit(std::move(p), tx("step.cover"));
        });
    });
}
