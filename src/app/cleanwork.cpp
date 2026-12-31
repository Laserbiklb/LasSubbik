// Окно программы и вкладка «Чистка кадра»: новая маска, правка мышью, карандаш и ластик, углы и сетка. Листы TabClean, StCleanDraw, WinCtxMask.
#include "captionwork.h"
#include "cleantab.h"
#include "bindmenu.h"
#include "keyrules.h"
#include "burnwindow.h"
#include "mainwindow.h"
#include "still.h"
#include <QColor>
#include <cmath>

namespace {
constexpr double kGrab = 10;                                   // ручка ловится с 10 точек экрана
QCursor sized(double dx, double dy) {
    const double a = std::remainder(std::atan2(dy, dx) * 180 / 3.14159265358979, 180);
    return QCursor(std::abs(a) < 22.5 ? Qt::SizeHorCursor : std::abs(a) > 67.5 ? Qt::SizeVerCursor : a > 0 ? Qt::SizeFDiagCursor : Qt::SizeBDiagCursor);
}
// Рамка маски там, где её видно: маска и сама может ехать за другой
core::MaskBox seen(const core::Project &p, const core::Mask &m, const core::MaskLook &l, std::int64_t at) { return core::shownBox(core::maskBox(m, l, at, p.settings()->width, p.settings()->height), core::rideNow(p, m.bind, at)); }
bool lockedMask(const core::Project &p, const core::Mask &m) { const auto t = p.get<core::Track>(m.track); return !t || t->locked; }
}  // namespace

void MainWindow::makeClean() {
    m_clean = new CleanTab(*m_left, *m_right, m_settings, this);
    m_clean->refuse = [this] { return m_voice->refuse(); };
    m_clean->say = [this](const QString &title, const QString &text) { m_messages->show(core::MessageKind::Info, title, text); };
    m_clean->onEdit = [this](core::Project p, const QString &title, const QString &merge) { if (!m_workspace->edit(std::move(p), title, merge)) { showMasks(m_workspace->project()); showClean(); } };
    m_clean->onLive = [this](const core::Project &p) { showMasks(p); showGrips(p); };
    m_clean->onHint = m_look->onHint;
    m_clean->record = [this] { return m_autokey; };
    m_clean->onPick = [this](const core::Id &id, bool more) {
        core::Picked s = more ? m_timeline->picked() : core::Picked{};
        const core::Picked unit = m_timeline->unit(id);
        if (more && s.contains(id)) for (const core::Id &x : unit) s.erase(x); else s.insert(unit.begin(), unit.end());
        m_maskMain = id;
        m_timeline->setPicked(s);
        // Маска в другом месте ролика: курсор — к её началу, иначе на видео её нет
        if (const auto m = m_workspace->project().get<core::Mask>(id); m && s.contains(id) && !m_player->playing() && (m_player->cursor() < m->start || m_player->cursor() >= m->end)) m_player->go(m->start, false);
        showClean();                                           // выбор мог и не поменяться, а текущая — другая
    };
    m_clean->onBind = [this](const char *title, const std::function<void(core::Project &)> &f, const char *said) { editBind(title, f, said); };
    m_clean->onRider = [this](const core::Id &id) {
        if (id == core::kMark) { setTab(Tab::Decor); m_decor->choose(DecorTab::What::Mark); return; }
        if (m_workspace->project().get<core::Mask>(id)) return m_clean->onPick(id, false);
        m_timeline->setPicked(m_timeline->unit(id));
    };
    m_clean->onDraw = [this](core::MaskForm f) { setMaskDraw(m_drawn && !m_drawn->object && m_drawn->form == f ? std::nullopt : std::optional(f)); };
    m_clean->canGood = [this] { return canPaint(); };
    m_clean->canBest = [this] { return canRefine(); };
    m_clean->onObject = [this] { if (m_drawn && m_drawn->object) setMaskDraw({}); else setMaskDraw(core::MaskForm::Rect, true); };
    m_clean->onFollow = [this](bool back) { startFollow(back, false); };
    m_clean->onTry = [this] { startFollow(false, true); };
    m_clean->onStopFollow = [this] { stopFollow(); };
    m_clean->onDots = [this](bool on) { setDots(on); };
    makeFollow();
    m_clean->onCancel = [this] { setMaskDraw({}); };
    m_clean->onPen = [this](CleanTab::Pen p) { setMaskPen(p); };
    m_clean->onTake = [this] { setMaskDraw({}); setMaskPen(CleanTab::Pen::None); m_take = Take{{}, 0, true}; m_hint->setHint(tx("mask.take.hint")); };
    m_clean->onMenu = [this](const core::Id &id, const QPoint &at) {
        m_maskMain = id;
        if (!m_timeline->picked().contains(id)) m_timeline->setPicked(m_timeline->unit(id)); else showClean();
        maskMenu(at, true);
    };
    m_clean->shoot = [this](const core::Project &p, std::int64_t at, int w, int h, std::function<void(const QImage &)> done) {
        if (m_tab != Tab::Clean || m_player->playing() || m_player->recording() || (m_mask && m_mask->on)) return false;       // пока тянут, миниатюра подождёт
        if (!m_smalls) m_smalls = std::make_unique<player::Still>(m_player->stage().indexes(), [this]() -> std::optional<LUID> { const auto *b = m_player->stage().baker(); return b ? b->card() : std::nullopt; });
        player::Still::Shot s;
        s.project = p;
        s.version = ++m_smallsOf;
        s.time = at;
        s.width = w;
        s.height = h;
        m_smalls->ask(std::move(s), [this, done = std::move(done), of = m_smallsOf](int width, int height, std::vector<std::uint32_t> dots) {
            QImage i;
            if (width > 0) i = QImage(reinterpret_cast<const uchar *>(dots.data()), width, height, width * 4, QImage::Format_RGB32).copy();
            QMetaObject::invokeMethod(this, [this, done, i, of] { if (of == m_smallsOf) done(i); }, Qt::QueuedConnection);
        });
        return true;
    };
    connect(m_player, &Player::stateChanged, this, [this] {
        if (m_player->playing()) { setMaskDraw({}); setMaskPen(CleanTab::Pen::None); setDots(false); }           // рисуют на паузе
        else m_clean->framesReady();
    });
    connect(m_player, &Player::moved, this, [this] {
        if (m_tab != Tab::Clean || (m_mask && m_mask->on) || previewFull() || m_player->showing()) return;
        if (m_player->playing() && restPanel()) m_panelLate.start(70);
        else { m_panelLate.stop(); m_clean->setTime(m_player->place()); }
        showGrips(m_workspace->project());
    });
    showClean();
}

void MainWindow::showClean() {
    if (!m_clean) return;
    if (m_tab != Tab::Clean) {
        setMaskDraw({});
        setMaskPen(CleanTab::Pen::None);
        setMaskPull(CleanTab::Pull::None);
        setDots(false);
        if (m_smalls) { ++m_smallsOf; m_smalls->rest(); m_clean->framesLost(); }                 // видеопамять — тем, кто работает
        return;
    }
    m_clean->show(m_workspace->project(), m_timeline->picked(), m_timeline->picked().contains(m_maskMain) ? m_maskMain : m_timeline->taken(), m_player->place());
    if (m_drawn && (m_player->empty() || m_player->recording())) setMaskDraw({});
    checkMaskModes();
}

// Маску удалили, выбрали другую или заперли — карандаш и сетка закрываются
void MainWindow::checkMaskModes() {
    const auto m = m_workspace->project().get<core::Mask>(m_modeMask);
    const bool good = m && m_clean->masks().size() == 1 && m_clean->main() == m_modeMask && !lockedMask(m_workspace->project(), *m) && !m_player->recording();
    checkObject();
    if (good) { if (m_maskPull != CleanTab::Pull::None && m_formBar) { const core::MaskLook l = core::lookOf(*m); m_formBar->flat()->setEnabled(l.corners || !(l.mesh == core::Mesh())); } return; }
    setMaskPen(CleanTab::Pen::None);
    setMaskPull(CleanTab::Pull::None);
    setDots(false);
}

bool MainWindow::cleanTab() const { return m_tab == Tab::Clean && m_clean && !previewFull() && !m_player->empty() && !m_player->recording(); }
core::Spot MainWindow::spotAt(const QPointF &px) const {
    const core::Rect f = m_player->frameRect();
    const auto s = m_workspace->project().settings();
    return {(px.x() - f.x) * s->width / std::max(1, f.w), (px.y() - f.y) * s->height / std::max(1, f.h)};
}

// ---------------------------------------------------------------- новая маска

void MainWindow::setMaskDraw(std::optional<core::MaskForm> f, bool object) {
    if (!f && !m_drawn) return;
    if (f) {
        stopObject();
        setDots(false);
        if (m_burn) m_burn->close();
        if (m_voice->refuse()) return;
        if (m_player->empty()) { m_messages->show(core::MessageKind::Info, tx("pen.no.video")); return; }
        if (m_player->playing()) m_player->pause();
        stopFrameBox();
        setPencil(false);
        setMaskPen(CleanTab::Pen::None);
        setMaskPull(CleanTab::Pull::None);
        if (m_take) stopTake();
        m_maskOver = {};
        m_drawn.emplace();
        m_drawn->form = *f;
        m_drawn->object = object;
        m_preview->setFocus();
    } else m_drawn.reset();
    m_clean->setDraw(f, object);
    if (!f) m_preview->unsetCursor();
    showGrips(m_workspace->project());
    showHint();
}

bool MainWindow::finishDraw() {
    if (!m_drawn) return false;
    const Drawn d = *m_drawn;
    const auto s = m_workspace->project().settings();
    const auto part = [&](const core::Spot &q) { return core::Spot{q.x / s->width, q.y / s->height}; };
    core::NewMask n;
    n.form = d.form;
    if (d.form == core::MaskForm::Poly) { for (const core::Spot &q : d.dots) n.points.push_back(part(q)); }
    else if (d.from && d.to) { 
        n.from = part(*d.from);
        n.to = part(*d.to);
        // Тоньше сотой доли кадра маски не бывает: в сильном приближении такую легко обвести
        const auto widen = [](double &a, double &b) { if (std::abs(a - b) >= .0101) return; const double m = std::clamp((a + b) / 2, .00505, .99495); a = m - .00505; b = m + .00505; };
        widen(n.from.x, n.to.x);
        widen(n.from.y, n.to.y);
    }
    const bool enough = d.form == core::MaskForm::Poly ? d.dots.size() >= 3 : d.from && d.to;
    setMaskDraw({});
    if (!enough || m_voice->refuse()) return true;             // точек мало — ничего не создано
    core::Project p = m_workspace->project();
    const core::Id id = core::addMask(p, n, m_player->place(), {.masks = tx("track.masks").toStdString()});
    if (id && goodByDefault()) core::changeMask(p, id, [](core::MaskLook &l) { l.quality = 1; });
    if (!id || !m_workspace->edit(std::move(p), tx("step.mask.new"))) return true;
    m_maskMain = id;
    m_timeline->setPicked(m_timeline->unit(id));
    m_hint->flash(tx("mask.made"), 6000);
    if (d.object) findObject(id, n.from, n.to);
    return true;
}

// ---------------------------------------------------------------- режимы

// Правка масок сразу на видео; с карандашом или ластиком — вместе с начатым штрихом
void MainWindow::showMasks(core::Project p) {
    if (m_maskPen != CleanTab::Pen::None) {
        if (m_stroke && m_stroke->dots.size()) core::penMask(p, m_modeMask, m_player->place(), m_stroke->dots, m_clean->brush(), m_stroke->cut);
        core::veilMask(p, m_modeMask);
        m_penShown = p;
    }
    m_player->showLive(p, m_player->cursor());
}

void MainWindow::setMaskPen(CleanTab::Pen pen) {
    if (pen == m_maskPen) return;
    using P = CleanTab::Pen;
    if (pen != P::None) {
        if (m_voice->refuse()) return;
        const auto m = m_workspace->project().get<core::Mask>(m_clean->main());
        const char *why = !m || m_clean->masks().size() != 1 ? "mask.pen.none" : lockedMask(m_workspace->project(), *m) ? "mask.pen.locked" : !core::lookOf(*m).on ? "mask.pen.off" : followed(m->id) ? "track.busy" : nullptr;
        if (why) { m_messages->show(core::MessageKind::Info, tx(why)); return; }
        if (m_player->playing()) m_player->pause();
        setPencil(false);
        setMaskDraw({});
        setMaskPull(CleanTab::Pull::None);
        setDots(false);
        if (m_take) stopTake();
        m_modeMask = m->id;
        m_maskOver = {};
        m_preview->setFocus();
    } else { m_penLast.reset(); m_penAt.reset(); }
    m_stroke.reset();
    m_maskPen = pen;
    m_clean->setPen(pen);
    showMasks(m_workspace->project());
    if (pen == P::None) m_penShown = {};
    if (pen == P::None) m_preview->unsetCursor();
    showGrips(m_workspace->project());
    showHint();
}

void MainWindow::setMaskPull(CleanTab::Pull pull) {
    if (pull == m_maskPull) return;
    using P = CleanTab::Pull;
    if (pull != P::None) {
        const auto m = m_workspace->project().get<core::Mask>(m_clean->main());
        if (!m || m_voice->refuse()) return;
        if (followed(m->id)) return void(m_messages->show(core::MessageKind::Info, tx("track.busy")));
        if (!core::lookOf(*m).on) return void(m_messages->show(core::MessageKind::Info, tx("mask.pen.off")));
        if (m_player->place() < m->start || m_player->place() >= m->end) return void(m_messages->show(core::MessageKind::Info, tx("mask.pen.away")));
        if (m_player->playing()) m_player->pause();
        setPencil(false);
        setMaskDraw({});
        setMaskPen(CleanTab::Pen::None);
        setDots(false);
        if (m_take) stopTake();
        setForming({}, Forming::None);
        m_modeMask = m->id;
        if (!m_formBar) m_formBar = new FormBar(this);
        m_formBar->onDone = [this] { setMaskPull(P::None); };
        m_formBar->onFlat = [this] { editMask("step.form.flat", [this](core::Project &p) { core::straighten(p, m_modeMask); }); };
        m_formBar->setText(tx(pull == P::Mesh ? "form.mesh" : "form.corners"));
        m_formBar->show();
        m_textPlace.start(40, this);
    }
    m_maskPull = pull;
    if (pull == P::None) {
        if (m_formBar && m_forming == Forming::None) m_formBar->hide();
        if (!videoText() && m_forming == Forming::None) m_textPlace.stop();
    } else { placeFormBar(); checkMaskModes(); }
    showGrips(m_workspace->project());
    showHint();
}

bool MainWindow::editMask(const char *title, const std::function<void(core::Project &)> &f) {
    if (m_voice->refuse()) return false;
    core::Project p = m_workspace->project();
    f(p);
    return m_workspace->edit(std::move(p), tx(title));
}

QString MainWindow::cleanHint() const {
    if (m_drawn && m_drawn->form == core::MaskForm::Poly) return tx("clean.draw.hint");
    if (m_drawn && m_drawn->object) return tx("object.hint");
    if (m_object) return tx("object.task") + QStringLiteral("…");
    if (m_dotting) return tx("track.dots.hint");
    if (m_clean && followed(m_clean->main())) return tx("track.busy.hint");
    if (m_maskPen != CleanTab::Pen::None) return tx(m_maskPen == CleanTab::Pen::Eraser ? "mask.eraser.hint" : "mask.pencil.hint");
    if (m_maskPull != CleanTab::Pull::None) return tx(m_maskPull == CleanTab::Pull::Mesh ? "mask.mesh.hint" : "mask.corners.hint");
    return tabHint(Tab::Clean) + (!m_drawn && m_clean && !m_clean->masks().empty() ? tx("mask.delete.hint") : QString());
}

// ---------------------------------------------------------------- рамки на видео

namespace {
engine::PreviewScene::Grips empty(const core::Project &p) { engine::PreviewScene::Grips g{{}, *p.settings(), {}, {}}; g.handles = false; return g; }
}

void MainWindow::cleanGrips(const core::Project &p, std::optional<engine::PreviewScene::Grips> &g) {
    if (!cleanTab() || m_take) return;
    engine::PreviewScene::Grips own = empty(p);
    bool any = false;
    if (m_drawn) {
        auto &d = own.draft;
        if (m_drawn->form == core::MaskForm::Poly) { d.line = d.dots = m_drawn->dots; if (!d.line.empty()) d.next = m_drawn->next; }
        else if (m_drawn->from && m_drawn->to) {
            const core::Spot a = *m_drawn->from, b = *m_drawn->to;
            d.closed = true;
            if (m_drawn->form == core::MaskForm::Rect) d.line = {a, {b.x, a.y}, b, {a.x, b.y}};
            else for (int i = 0; i < 72; ++i) { const double t = i * 3.14159265358979 / 36; d.line.push_back({(a.x + b.x) / 2 + std::cos(t) * (b.x - a.x) / 2, (a.y + b.y) / 2 + std::sin(t) * (b.y - a.y) / 2}); }
        }
        any = !d.line.empty();
        if (any) g = own;
        return;
    }
    const core::Picked &picked = m_timeline->picked();
    int count = 0;
    for (const core::Id &id : picked) count += bool(p.get<core::Mask>(id));
    for (const core::MaskNow &m : core::masksAt(p, m_player->place(), true)) {
        const core::Id &id = m.mask->id;
        const bool mine = picked.contains(id);
        if (!mine && !(count == 0 && id == m_maskOver)) continue;
        const core::MaskBox b = seen(p, *m.mask, m.look, m_player->place());
        const bool dead = !m.look.on || lockedMask(p, *m.mask) || followed(id) || (m_dotting && id == m_modeMask);
        any = true;
        if (mine && m_maskPull == CleanTab::Pull::Mesh && id == m_modeMask) {
            const core::Mesh &z = m.look.mesh;
            const auto run = [&](bool along, double t) { auto &l = own.lines.emplace_back(); for (int i = 0; i <= 48; ++i) l.push_back(along ? core::onMask(b, z, i / 48., t) : core::onMask(b, z, t, i / 48.)); };
            for (int i = 0; i < z.rows(); ++i) run(true, z.flat(i * z.cols()).y);
            for (int i = 0; i < z.cols(); ++i) run(false, z.flat(i).x);
            for (int i = 0; i < z.cols() * z.rows(); ++i) { const core::Spot s = z.point(i); own.pins.push_back(core::onMask(b, core::Mesh(), s.x, s.y)); own.knots.push_back(char(z.knot(i))); }
        } else if (dead || count > 1 || m_maskPen != CleanTab::Pen::None) own.more.push_back(core::frameOf(b));
        else { own.box = core::frameOf(b); own.handles = true; own.corners = mine && m_maskPull == CleanTab::Pull::Corners && id == m_modeMask; }
    }
    if (m_mask && m_mask->drag) { own.lineX = m_mask->drag->lineX(); own.lineY = m_mask->drag->lineY(); }
    if (m_maskPen != CleanTab::Pen::None && m_penAt) {
        const bool cut = m_stroke ? m_stroke->cut : m_maskPen == CleanTab::Pen::Eraser;
        own.brush = engine::PreviewScene::Grips::Brush{*m_penAt, core::Canvas(p).dots(m_clean->brush()), cut, true, {}};
        any = true;
    }
    if (followGrips(p, own)) any = true;
    if (any) g = own;
}

// Что под мышью: выделенные первыми, дальше верхняя. Запертых и выключенных мышь не трогает
std::pair<core::Id, core::MaskHit> MainWindow::maskAt(const QPointF &px, const core::Id &below) const {
    if (!cleanTab()) return {};
    const core::Project &p = m_workspace->project();
    const core::Rect f = m_player->frameRect();
    if (f.w <= 0) return {};
    const double k = m_preview->devicePixelRatioF() * p.settings()->width / f.w;               // точек кадра в точке экрана
    const core::MaskReach reach{kGrab * k, engine::PreviewScene::kTurnFar * k, double(p.settings()->width), double(p.settings()->height)};
    const core::Spot q = spotAt(px);
    const core::Picked &picked = m_timeline->picked();
    int count = 0;
    for (const core::Id &id : picked) count += bool(p.get<core::Mask>(id));
    std::pair<core::Id, core::MaskHit> best;
    const auto all = core::masksAt(p, m_player->place(), true);
    if (below) {                                               // следующая под этой; внизу — снова верхняя
        std::vector<core::Id> under;
        for (auto i = all.rbegin(); i != all.rend(); ++i) if (i->look.on && !lockedMask(p, *i->mask) && core::hitMask(seen(p, *i->mask, i->look, m_player->place()), q.x, q.y, reach, false, false).what) under.push_back(i->mask->id);
        const auto at = std::find(under.begin(), under.end(), below);
        if (at == under.end() || under.size() < 2) return {};
        return {at + 1 == under.end() ? under.front() : *(at + 1), {core::MaskHit::Body, -1}};
    }
    for (const bool mine : {true, false}) for (auto i = all.rbegin(); i != all.rend(); ++i) {
        const core::Id &id = i->mask->id;
        if (picked.contains(id) != mine || !i->look.on || lockedMask(p, *i->mask)) continue;
        const core::MaskBox b = seen(p, *i->mask, i->look, m_player->place());
        const bool mode = mine && id == m_modeMask;
        if (mode && m_maskPull == CleanTab::Pull::Mesh) {
            if (const int pin = core::hitPin(b, i->look.mesh, q.x, q.y, reach.grab); pin >= 0) return {id, {core::MaskHit::Pin, pin}};
            double u = 0, v = 0;
            if (core::inMask(b, i->look.mesh, q, u, v)) return {id, {core::MaskHit::Body, -1}};       // сам лист, и за рамкой тоже
            continue;
        }
        const bool grips = mine || (count == 0 && id == m_maskOver);
        const core::MaskHit h = core::hitMask(b, q.x, q.y, reach, mode && m_maskPull == CleanTab::Pull::Corners, grips);
        if (h.what) return {id, h};
        double u = 0, v = 0;
        if (core::spills(i->look.mesh) && core::inMask(b, i->look.mesh, q, u, v)) return {id, {core::MaskHit::Body, -1}};
    }
    return best;
}

// ---------------------------------------------------------------- мышь

bool MainWindow::pressClean(const QPointF &px, Qt::KeyboardModifiers k, bool right) {
    if (!cleanTab()) return false;
    const core::Project &p = m_workspace->project();
    const double w = p.settings()->width, h = p.settings()->height;
    core::Spot q = spotAt(px);
    if (m_drawn) {
        if (right) return false;                               // правая кнопка — отмена, её ловит меню
        q = {std::clamp(q.x, 0., w), std::clamp(q.y, 0., h)};
        if (m_drawn->form != core::MaskForm::Poly) { m_drawn->from = q; m_drawn->to.reset(); return true; }
        auto &d = m_drawn->dots;
        if (d.size() >= 3 && std::abs(q.x - d[0].x) + std::abs(q.y - d[0].y) < std::min(.04 * h, 12 * m_preview->devicePixelRatioF() * w / std::max(1, m_player->frameRect().w))) { finishDraw(); return true; }
        if (d.empty() || !(d.back() == q)) d.push_back(q);
        m_drawn->next = q;
        showGrips(p);
        return true;
    }
    if (m_maskPen != CleanTab::Pen::None) {
        if (m_voice->refuse()) return true;
        const auto m = p.get<core::Mask>(m_modeMask);
        if (!m || m_player->place() < m->start || m_player->place() >= m->end) { m_messages->show(core::MessageKind::Info, tx("mask.pen.away")); return true; }
        m_penAt = q;
        m_stroke = Stroke{right || m_maskPen == CleanTab::Pen::Eraser, {}, right};
        if ((k & Qt::ShiftModifier) && m_penLast) m_stroke->dots.push_back(*m_penLast);
        m_stroke->dots.push_back(q);
        showMasks(p);
        showGrips(p);
        return true;
    }
    if (m_dotting) { if (right) setDots(false); else pressDot(px, k); return true; }
    if (right) return false;
    auto [id, hit] = maskAt(px);
    using H = core::MaskHit;
    if (!hit.what) {                                           // мимо: выделение снято; сетка и углы не закрываются
        if (m_maskPull != CleanTab::Pull::None) return true;
        m_maskOver = {};
        if (!m_timeline->picked().empty()) m_timeline->setPicked({});
        showGrips(m_workspace->project());
        return false;
    }
    if (m_player->playing()) m_player->pause();
    const bool mine = m_timeline->picked().contains(id);
    if (m_maskPull != CleanTab::Pull::None && !(id == m_modeMask)) return true;
    m_maskMain = id;
    if (!mine) m_timeline->setPicked(m_timeline->unit(id)); else showClean();
    m_maskOver = id;
    if (followed(id)) { m_messages->show(core::MessageKind::Info, tx("track.busy")); return true; }
    if (m_maskPull == CleanTab::Pull::Mesh && (k & Qt::AltModifier)) { addMaskPoint(px); return true; }
    if (hit.what == H::Corner && (k & Qt::ControlModifier)) hit.what = H::Lean;                  // решается в момент нажатия
    m_mask.emplace();
    m_mask->px = px;
    m_mask->mask = id;
    m_mask->hit = hit;
    m_mask->click = mine && hit.what == H::Body && m_maskPull == CleanTab::Pull::None;
    showGrips(m_workspace->project());
    return true;
}

void MainWindow::pullClean(const QPointF &px, Qt::KeyboardModifiers k) {
    const core::Project &p = m_workspace->project();
    const double w = p.settings()->width, h = p.settings()->height;
    core::Spot q = spotAt(px);
    if (m_drawn) {
        if (m_drawn->form != core::MaskForm::Poly && m_drawn->from) { m_drawn->to = core::Spot{std::clamp(q.x, 0., w), std::clamp(q.y, 0., h)}; showGrips(p); }
        return;
    }
    if (m_stroke) {
        m_penAt = q;
        const core::Spot &last = m_stroke->dots.back();
        if (std::hypot(q.x - last.x, q.y - last.y) >= std::max(.5, .2 * core::Canvas(p).dots(m_clean->brush()))) { m_stroke->dots.push_back(q); showMasks(p); }
        showGrips(p);
        return;
    }
    if (!m_mask) return;
    if (!m_mask->on) {
        if ((px - m_mask->px).manhattanLength() < 4 * m_preview->devicePixelRatioF()) return;
        if (m_voice->refuse()) { m_mask.reset(); return; }
        m_mask->on = true;
        m_mask->now = p;                                       // пока ничего не сдвинулось, отпускать нечего
        const core::Spot from = spotAt(m_mask->px);
        if (m_mask->hit.what != core::MaskHit::Pin && m_maskPull != CleanTab::Pull::Mesh) m_mask->drag = std::make_unique<core::MaskDrag>(p, m_timeline->picked(), m_mask->mask, m_mask->hit, from.x, from.y, m_player->place(), m_autokey);
    }
    if (m_mask->drag) m_mask->now = m_mask->drag->to({q.x, q.y, bool(k & Qt::ShiftModifier), optionOn(m_settings, "magnet") != bool(k & Qt::ControlModifier), (k & Qt::ControlModifier) && (k & Qt::AltModifier) && (k & Qt::ShiftModifier)});
    else {
        const auto m = p.get<core::Mask>(m_mask->mask);
        const core::MaskLook l = core::lookOf(*m);
        const core::MaskBox b = seen(p, *m, l, m_player->place());
        double u0 = 0, v0 = 0, u = 0, v = 0;
        if (!core::inMask(b, core::Mesh(), spotAt(m_mask->px), u0, v0) || !core::inMask(b, core::Mesh(), q, u, v)) return;
        core::Mesh mesh = l.mesh;
        if (m_mask->hit.what == core::MaskHit::Pin) {
            const core::Spot at = mesh.point(m_mask->hit.corner);
            core::pullPin(mesh, m_mask->hit.corner, at.x + u - u0, at.y + v - v0);
        } else {
            double lu = 0, lv = 0;
            if (!core::inMask(b, l.mesh, spotAt(m_mask->px), lu, lv)) return;
            core::pullLeaf(mesh, std::clamp(lu, 0., 1.), std::clamp(lv, 0., 1.), {u - u0, v - v0});
        }
        m_mask->now = p;
        core::changeMask(m_mask->now, m_mask->mask, [&](core::MaskLook &z) { z.mesh = mesh; });
    }
    showMasks(m_mask->now);
    if (!restPanel()) m_clean->show(m_mask->now, m_timeline->picked(), m_maskMain, m_player->place());
    showGrips(m_mask->now);
}

void MainWindow::dropClean(const QPointF &px) {
    if (m_drawn) {
        if (m_drawn->form != core::MaskForm::Poly && m_drawn->from) {
            pullClean(px, {});
            const core::Spot a = *m_drawn->from, b = *m_drawn->to;
            const core::Rect f = m_player->frameRect();
            const double k = double(f.w) / m_workspace->project().settings()->width / m_preview->devicePixelRatioF();
            if (std::max(std::abs(a.x - b.x), std::abs(a.y - b.y)) * k < 4 && !m_drawn->object) { m_drawn->from.reset(); m_drawn->to.reset(); showGrips(m_workspace->project()); return; }     // просто щелчок — ждём рамку
            // «По объекту»: щелчок или рамка в полоску — точка в месте нажатия
            const auto s = m_workspace->project().settings();
            if (m_drawn->object && (std::max(std::abs(a.x - b.x), std::abs(a.y - b.y)) * k < 2 || std::abs(a.x - b.x) < .01 * s->width || std::abs(a.y - b.y) < .01 * s->height)) {
                setMaskDraw({});
                const core::Spot q{a.x / s->width, a.y / s->height};
                if (!m_voice->refuse()) findObject({}, q, q);
                return;
            }
            finishDraw();
        }
        return;
    }
    if (m_stroke) {
        const Stroke s = *std::exchange(m_stroke, {});
        m_penLast = s.dots.back();
        core::Penned r = core::Penned::No;
        editMask(s.cut ? "step.mask.eraser" : "step.mask.pencil", [&](core::Project &p) { r = core::penMask(p, m_modeMask, m_player->place(), s.dots, m_clean->brush(), s.cut); });
        if (r == core::Penned::No) showMasks(m_workspace->project());        // мимо: показанное убирается
        if (r == core::Penned::Clipped || r == core::Penned::Led) m_messages->show(core::MessageKind::Info, tx(r == core::Penned::Led ? "mask.pen.led" : "mask.pen.clipped"));
        showGrips(m_workspace->project());
        return;
    }
    auto press = std::exchange(m_mask, {});
    if (!press) return;
    if (!press->on) {                                          // щелчок по выбранной: следующая под ней
        if (press->click) if (const core::Id id = maskAt(px, press->mask).first) { m_maskMain = id; m_timeline->setPicked(m_timeline->unit(id)); }
        return;
    }
    using H = core::MaskHit;
    const auto was = m_workspace->project().get<core::Mask>(press->mask);
    const bool free = was && core::lookOf(*was).corners.has_value();
    const char *title = press->hit.what == H::Pin || m_maskPull == CleanTab::Pull::Mesh ? "step.mask.mesh" : press->hit.what == H::Turn ? "step.mask.turn" : press->hit.what == H::Body ? "step.mask.move" : press->hit.what == H::Lean || free ? "step.mask.lean" : "step.mask.size";
    if (core::same(press->now, m_workspace->project()) || !m_workspace->edit(std::move(press->now), tx(title))) { showMasks(m_workspace->project()); showClean(); }
    showGrips(m_workspace->project());
}

// Esc: сначала начатое мышью, потом режим
bool MainWindow::cancelClean() {
    if (m_stroke) { m_stroke.reset(); showMasks(m_workspace->project()); showGrips(m_workspace->project()); return true; }
    if (auto press = std::exchange(m_mask, {}); press && press->on) {
        showMasks(m_workspace->project());
        showClean();
        showGrips(m_workspace->project());
        return true;
    }
    if (m_drawn) { setMaskDraw({}); return true; }
    if (m_dotting) { setDots(false); return true; }
    if (m_maskPen != CleanTab::Pen::None) { setMaskPen(CleanTab::Pen::None); return true; }
    if (m_maskPull != CleanTab::Pull::None) { setMaskPull(CleanTab::Pull::None); return true; }
    return false;
}

std::optional<QCursor> MainWindow::overClean(const QPointF &px, Qt::KeyboardModifiers mods) {
    if (!cleanTab()) return {};
    if (m_drawn) {
        if (m_drawn->form == core::MaskForm::Poly && !m_drawn->dots.empty()) { m_drawn->next = spotAt(px); showGrips(m_workspace->project()); }
        return QCursor(Qt::CrossCursor);
    }
    if (m_object) return QCursor(Qt::BusyCursor);
    if (m_dotting) return QCursor(Qt::CrossCursor);
    if (m_maskPen != CleanTab::Pen::None) { m_penAt = spotAt(px); showGrips(m_workspace->project()); return QCursor(Qt::BlankCursor); }
    using H = core::MaskHit;
    const auto [id, hit] = maskAt(px);
    if (!(id == m_maskOver)) { m_maskOver = id; showGrips(m_workspace->project()); }
    if (!hit.what) return {};
    if (followed(id)) return QCursor(Qt::ForbiddenCursor);
    if (hit.what == H::Turn) return turnCursor();
    if (hit.what == H::Lean || hit.what == H::Pin || (hit.what == H::Corner && (mods & Qt::ControlModifier))) return QCursor(Qt::CrossCursor);
    if (hit.what == H::Body) return QCursor(Qt::SizeAllCursor);
    const core::Project &p = m_workspace->project();
    const auto m = p.get<core::Mask>(id);
    const core::MaskBox b = seen(p, *m, core::lookOf(*m), m_player->place());
    const std::size_t i = std::size_t(hit.corner), n = (i + 1) % 4;
    if (hit.what == H::Corner) { const core::Way w = core::cornerWay({b.at[0].x, b.at[1].x, b.at[2].x, b.at[3].x}, {b.at[0].y, b.at[1].y, b.at[2].y, b.at[3].y}, hit.corner); return sized(w.x, w.y); }
    return sized(b.at[n].y - b.at[i].y, b.at[i].x - b.at[n].x);
}

void MainWindow::leaveClean() {
    if (!m_penAt && !m_maskOver && !(m_drawn && m_drawn->next)) return;
    m_penAt.reset();
    m_maskOver = {};
    if (m_drawn) m_drawn->next.reset();
    showGrips(m_workspace->project());
}

// Новая точка сетки: через это место идут новые линии, форма та же
void MainWindow::addMaskPoint(const QPointF &px) {
    const core::Project &p = m_workspace->project();
    const auto m = p.get<core::Mask>(m_modeMask);
    if (!m || m_voice->refuse()) return;
    const core::MaskLook l = core::lookOf(*m);
    double u = 0, v = 0;
    core::Mesh mesh = l.mesh;
    if (core::inMask(seen(p, *m, l, m_player->place()), l.mesh, spotAt(px), u, v) && mesh.split(u, v)) editMask("step.mask.mesh.add", [&, id = m_modeMask](core::Project &x) { core::changeMask(x, id, [&](core::MaskLook &z) { z.mesh = mesh; }); });
    else m_hint->flash(tx("form.line.no"), 5000);
}

bool MainWindow::twiceClean(const QPointF &px) {
    if (m_maskPull == CleanTab::Pull::Mesh) {                  // двойной щелчок по сетке — точка
        m_mask.reset();
        const auto [id, hit] = maskAt(px);
        // Мелкая ручка рядом не мешает: ставится и поверх неё. На узле точка уже есть
        const auto m = id == m_modeMask ? m_workspace->project().get<core::Mask>(id) : nullptr;
        if (m && !followed(id) && (hit.what == core::MaskHit::Body || (hit.what == core::MaskHit::Pin && !core::lookOf(*m).mesh.knot(hit.corner)))) addMaskPoint(px);
        return true;
    }
    if (!m_drawn || m_drawn->form != core::MaskForm::Poly) return false;       // точку уже поставило первое нажатие
    finishDraw();
    return true;
}

bool MainWindow::menuClean(const QPointF &px, const QPoint &global) {
    if (m_drawn) { setMaskDraw({}); return true; }
    if (m_dotting) { setDots(false); return true; }
    if (m_maskPen != CleanTab::Pen::None) return true;
    const auto [id, hit] = maskAt(px);
    if (hit.what == core::MaskHit::Pin) {
        core::Mesh mesh = core::lookOf(*m_workspace->project().get<core::Mask>(id)).mesh;
        if (mesh.extra(hit.corner) && mesh.drop(hit.corner)) editMask("step.mask.mesh.drop", [&, mask = id](core::Project &p) { core::changeMask(p, mask, [&](core::MaskLook &l) { l.mesh = mesh; }); });
        else m_hint->flash(tx("form.point.no"), 5000);
        return true;
    }
    if (!id) return false;
    if (m_player->playing()) m_player->pause();
    m_maskMain = id;
    if (!m_timeline->picked().contains(id)) m_timeline->setPicked(m_timeline->unit(id)); else showClean();
    maskMenu(global, false, px);
    return true;
}

// Лист WinCtxMask; в списке — ещё «Включена»
void MainWindow::maskMenu(const QPoint &global, bool list, const std::optional<QPointF> &px) {
    const core::Project &p = m_workspace->project();
    const auto m = p.get<core::Mask>(m_clean->main());
    if (!m) return;
    const core::MaskLook l = core::lookOf(*m);
    const bool open = !lockedMask(p, *m) && !followed(m->id), one = m_clean->masks().size() == 1;
    auto *menu = new Menu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    QList<MenuItem> all;
    const auto item = [&](const char *text, bool can, std::function<void()> run) -> MenuItem & { MenuItem i; i.text = tx(text); i.enabled = can; i.run = std::move(run); all << i; return all.last(); };
    if (px && m_maskPull == CleanTab::Pull::Mesh && m->id == m_modeMask) { item("form.point.add", open, [this, px = *px] { addMaskPoint(px); }); all << MenuItem::separator(); }
    if (list) {
        item("mask.on", open, [this, on = !l.on] { editMask(on ? "step.mask.on" : "step.mask.off", [&](core::Project &q) { for (const core::Id &id : m_clean->masks()) core::changeMask(q, id, [on](core::MaskLook &z) { z.on = on; }); }); }).checked = l.on;
        all << MenuItem::separator();
    }
    {
        MenuItem ways;
        ways.text = tx("mask.cover");
        ways.enabled = open;
        ways.sub = [this, now = l.way] {
            QList<MenuItem> r;
            const core::WayNames names = wayNames();
            for (const core::MaskWay w : {core::MaskWay::Erase, core::MaskWay::Blur, core::MaskWay::Color}) {
                MenuItem i;
                i.text = QString::fromStdString(names[std::size_t(w)]);
                i.checked = w == now;
                i.run = [this, w] { editMask("step.mask.way", [&](core::Project &q) { for (const core::Id &id : m_clean->masks()) core::changeMask(q, id, [w](core::MaskLook &z) { z.way = w; }); }); };
                r << i;
            }
            return r;
        };
        all << ways;
    }
    all << bindMenu();
    all << MenuItem::separator();
    all << readItem();
    {
        MenuItem form;
        form.text = tx("cue.shape");
        form.enabled = open;
        // У формы, найденной слежением, отдельных углов нет: на каждом кадре она своя
        form.sub = [this, one, own = core::formed(*m), any = l.corners || !(l.mesh == core::Mesh())] {
            QList<MenuItem> f;
            const auto mode = [&](const char *text, CleanTab::Pull what, bool can) { MenuItem x; x.text = tx(text); x.enabled = can; x.checked = m_maskPull == what; x.run = [this, what] { setMaskPull(m_maskPull == what ? CleanTab::Pull::None : what); }; f << x; };
            mode("form.corners.pull", CleanTab::Pull::Corners, one && !own);
            if (own) f.last().hint = tx("form.corners.formed");
            mode("form.mesh.pull", CleanTab::Pull::Mesh, one);
            MenuItem flat;
            flat.text = tx("form.flat");
            flat.enabled = any;
            flat.run = [this] { editMask("step.form.flat", [this](core::Project &q) { for (const core::Id &id : m_clean->masks()) core::straighten(q, id); }); };
            f << MenuItem::separator() << flat;
            return f;
        };
        all << form;
    }
    all << MenuItem::separator() << maskPresets(m->id, open ? std::vector<core::Id>(m_clean->masks().begin(), m_clean->masks().end()) : std::vector<core::Id>());
    all << MenuItem::separator();
    item("menu.duplicate", open, [this] { copyAbove(); });
    item("film.whole", open, [this] {
        editMask("film.whole", [this](core::Project &q) { for (const core::Id &id : m_clean->masks()) core::wholeFilm(q, id, {.masks = tx("track.masks").toStdString()}); });
    });
    item("menu.delete", open, [this] { m_timeline->erasePicked(); }).right = m_commands.key(QStringLiteral("delete"));
    menu->set(all);
    menu->popupAt(global);
}

// Alt + стрелки
bool MainWindow::nudgeMask(int dx, int dy, bool repeat) {
    if (!cleanTab() || m_clean->masks().empty() || m_drawn) return false;
    if (m_voice->refuse()) return true;
    core::Project p = m_workspace->project();
    core::Picked here;                                         // только те, что видны на этом кадре
    for (const core::MaskNow &m : core::masksAt(p, m_player->place())) if (m_timeline->picked().contains(m.mask->id)) here.insert(m.mask->id);
    if (here.empty()) return false;
    if (m_player->playing()) m_player->pause();
    if (!repeat) ++m_nudge;
    if (core::nudgeMasks(p, here, m_player->place(), dx, dy, m_autokey)) m_workspace->edit(std::move(p), tx("step.mask.move"), QStringLiteral("nudge mask %1").arg(m_nudge));
    showGrips(m_workspace->project());
    return true;
}

// Клавиши, пока рисуют или ведут мышь: правда — клавиша занята
bool MainWindow::cleanKey(const core::Key &k) {
    const bool bare = !k.alt && !k.ctrl && !k.shift;
    if ((m_stroke || (m_mask && m_mask->on) || (m_drawn && m_drawn->from)) && (k.vk == VK_SPACE || k.vk == VK_DELETE || k.vk == VK_BACK || (k.ctrl && (k.vk == 'Z' || k.vk == 'Y')))) return true;
    const bool line = m_drawn && m_drawn->form == core::MaskForm::Poly && !m_drawn->dots.empty();
    if (line && k.vk == VK_SPACE) return true;                 // начатый контур просмотр бы сбросил
    if (line && k.ctrl && !k.alt && !k.shift && k.vk == 'Z') { m_drawn->dots.pop_back(); showGrips(m_workspace->project()); return true; }
    if (m_drawn && bare && k.vk == VK_RETURN) { if (m_drawn->form == core::MaskForm::Poly) finishDraw(); return true; }
    if (m_drawn && bare && (k.vk == VK_BACK || k.vk == VK_DELETE)) {       // последняя точка контура
        if (!m_drawn->dots.empty()) { m_drawn->dots.pop_back(); showGrips(m_workspace->project()); }
        return true;
    }
    if (bare && k.vk == VK_RETURN && m_dotting) { setDots(false); return true; }
    if (bare && k.vk == VK_RETURN && m_maskPull != CleanTab::Pull::None) { setMaskPull(CleanTab::Pull::None); return true; }
    return false;
}

// «Взять с видео»: цвет кадра без выбранных масок
void MainWindow::takeMaskColor(const QPointF &px) {
    const core::Spot q = spotAt(px);
    core::Project p = m_workspace->project();
    const int w = p.settings()->width, h = p.settings()->height, x = int(std::floor(q.x)), y = int(std::floor(q.y));
    if (x < 0 || y < 0 || x >= w || y >= h) return;
    const std::vector<core::Id> masks = m_clean->masks();
    for (const core::Id &id : masks) core::changeMask(p, id, [](core::MaskLook &l) { l.on = false; });
    if (!m_colorShot) m_colorShot = std::make_unique<player::Still>(m_player->stage().indexes(), [this]() -> std::optional<LUID> { const auto *b = m_player->stage().baker(); return b ? b->card() : std::nullopt; });
    player::Still::Shot s;
    s.project = p;
    s.version = ++m_colorOf;
    s.time = m_player->place();
    s.width = w;
    s.height = h;
    m_colorShot->ask(std::move(s), [this, masks, x, y, of = m_colorOf, id = m_workspace->session().opened()](int width, int height, std::vector<std::uint32_t> dots) {
        double sum[3]{};
        int n = 0;
        for (int j = -2; j <= 2; ++j) for (int i = -2; i <= 2; ++i) if (x + i >= 0 && y + j >= 0 && x + i < width && y + j < height) { const std::uint32_t c = dots[std::size_t(y + j) * width + x + i]; sum[0] += c >> 16 & 255; sum[1] += c >> 8 & 255; sum[2] += c & 255; ++n; }
        const QString color = n ? QColor(int(std::lround(sum[0] / n)), int(std::lround(sum[1] / n)), int(std::lround(sum[2] / n))).name() : QString();
        QMetaObject::invokeMethod(this, [this, masks, color, of, id] {
            if (of != m_colorOf) return;
            m_colorShot->rest();                                    // видеопамять — тем, кто работает
            if (!(m_workspace->session().opened() == id)) return;
            if (color.isEmpty()) { m_messages->show(core::MessageKind::Info, tx("vfx.take.failed")); return; }
            m_voice->later([this, masks, color] { editMask("step.mask.color", [&](core::Project &q) { for (const core::Id &m : masks) core::changeMask(q, m, [&](core::MaskLook &l) { l.color = color.toStdString(); }); }); });
        }, Qt::QueuedConnection);
    });
}
