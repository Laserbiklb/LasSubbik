// Окно программы и вкладка «Профи»: место видео мышью на кадре, скорость, «Заменить».
#include "settingswindow.h"
#include "captionform.h"
#include "mainwindow.h"
#include "mixer.h"
#include "options.h"
#include "decortab.h"
#include "penbar.h"
#include "compound.h"
#include "keyrules.h"
#include "pick.h"
#include <fstream>
#include <QFileDialog>
#include <QPainter>
#include <cmath>

namespace {
constexpr double kReach = 9;                                   // ручка ловится с 9 точек
// Круговая стрелка: белая с тёмным краем, видна на любом кадре
}  // namespace

QCursor MainWindow::turnCursor() {
    static const QCursor c = [] {
        QPixmap m(24, 24);
        m.fill(Qt::transparent);
        QPainter p(&m);
        p.setRenderHint(QPainter::Antialiasing);
        for (const auto &[color, width] : {std::pair(QColor(0, 0, 0, 200), 4.), {QColor(255, 255, 255), 1.8}}) {
            p.setPen(QPen(color, width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.drawArc(QRectF(5, 5, 14, 14), 60 * 16, 290 * 16);
            p.drawPolyline(QPolygonF{QPointF(11.5, 3.2), QPointF(15.5, 5.9), QPointF(12.2, 9.4)});
        }
        return QCursor(m, 12, 12);
    }();
    return c;
}

void MainWindow::makePro() {
    m_pro = new ProTab(*m_right, m_settings, this);
    m_pro->refuse = [this] { return m_voice->refuse(); };
    m_pro->onEdit = [this](core::Project p, const QString &title, const QString &merge) { if (!m_workspace->edit(std::move(p), title, merge)) showPro(); };
    m_pro->onLive = [this](const core::Project &p) { m_player->showLive(p, m_player->cursor()); showGrips(p); };
    m_pro->shape = [this](const core::Id &media) { return shapeOf(media); };
    m_pro->onPace = [this](const std::vector<core::Id> &clips, const ProTab::Change &f, bool drop, const QString &merge) { changePace(clips, f, drop, merge); };
    m_pro->say = [this](const QString &title, const QString &text) { m_messages->show(core::MessageKind::Info, title, text); };
    m_timeline->onCurve = [this] { m_pro->refresh(); if (m_look) m_look->refresh(); };
    m_pro->record = [this] { return m_autokey; };
    m_pro->onPickColor = [this](const core::Id &clip, int effect) { m_take = Take{clip, effect}; m_hint->setHint(tx("vfx.take.hint")); };
    m_pro->onCube = [this](std::function<void(const core::Media &)> done) { askCube(std::move(done)); };
    m_pro->lost = [this](const core::Id &media) {
        const auto m = m_workspace->project().get<core::Media>(media);
        if (!m) return true;
        const auto i = m_cubes.find(m->path);
        if (i != m_cubes.end()) return !i->second;
        m_cubes[m->path] = true;                               // уже спросили
        auto there = std::make_shared<bool>(true);
        report::background(this, [there, path = m->path] { std::error_code ec; *there = std::filesystem::exists(core::realPath(path), ec); }, [this, there, path = m->path] { m_cubes[path] = *there; if (!*there) m_pro->shapesChanged(); });
        return false;
    };
    pickCube = [this] { return QFileDialog::getOpenFileName(this, tx("vfx.cube.pick"), m_settings.value(QStringLiteral("cubeFolder")).toString(), tx("vfx.cube.filter") + QStringLiteral(" (*.cube);;") + tx("import.filter.any") + QStringLiteral(" (*)")); };
    m_pro->onReplace = [this](const core::Id &id) { replaceClip(id); };
    pickReplace = [this](const QString &was) { return QFileDialog::getOpenFileName(this, tx(fileimport::kindOf(was) == fileimport::Kind::Image ? "pro.replace.pick.picture" : "pro.replace.pick"), QFileInfo(was).path(), fileimport::kindOf(was) == fileimport::Kind::Image ? fileimport::imageFilter() : fileimport::videoFilter()); };
    m_pro->live_ = [this] { return m_player->place(); };
    m_panelLate.setSingleShot(true);
    connect(&m_panelLate, &QTimer::timeout, this, [this] {
        if (previewFull() || m_caption || m_player->showing()) return;
        if (m_tab == Tab::Subs && m_look) return m_look->timeMoved();
        if (m_tab == Tab::Clean && m_clean && !(m_mask && m_mask->on)) return m_clean->setTime(m_player->place());
        if (m_tab != Tab::Decor || (m_press && m_press->drag)) return;
        m_pro->setTime(m_player->place());
        showGrips(m_workspace->project());
    });
    connect(m_player, &Player::moved, this, [this] {
        if (previewFull() || m_player->showing()) return;      // показ правки рисует рамки сам, по новому проекту
        if (m_tab == Tab::Subs && !m_caption) {
            // Пока идёт, числам хватит 15 раз в секунду; рамка — на каждом кадре
            if (m_player->playing() && restPanel()) m_panelLate.start(70);
            else { m_panelLate.stop(); if (m_look) m_look->timeMoved(); }
            return showGrips(m_workspace->project());
        }
        if (m_tab != Tab::Decor || m_caption || (m_press && m_press->drag)) return;
        if (restPanel()) return m_panelLate.start(70);         // чаще не нужно, но последнее время панель узнает
        m_panelLate.stop();
        m_pro->setTime(m_player->place());
        showGrips(m_workspace->project());
    });
    m_timeline->onSpeed = [this](const core::Id &clip, core::Speed s) { changePace({clip}, [s](core::Pace &p) { p.speed = s; }, true, {}); };
    m_timeline->paceRules = [this] { return core::PaceRules{optionOn(m_settings, "paceTogether"), optionOn(m_settings, "closeGaps")}; };
    m_timeline->onSpeedMenu = [this](const std::vector<core::Id> &clips, const QPoint &at) {
        if (m_voice->refuse()) return;
        auto *p = new SpeedPopup(m_workspace->project(), clips, optionOn(m_settings, "timeInFrames"), this);
        p->onDone = [this, clips](core::Speed s) { changePace(clips, [s](core::Pace &x) { x.speed = s; }, true, {}); };
        const QRect screen = QGuiApplication::screenAt(at) ? QGuiApplication::screenAt(at)->availableGeometry() : QRect(at, QSize(1, 1));
        p->placeBody({qBound(screen.left(), at.x(), screen.right() - p->body().width()), qBound(screen.top(), at.y(), screen.bottom() - p->body().height())});
        p->show();
        p->speed()->setFocus();
        p->speed()->selectAll();
        m_speedPopup = p;
    };
    Player::FrameMouse &m = m_player->frameMouse;
    m.press = [this](const QPointF &px, Qt::KeyboardModifiers k) {
        if (m_burn) { pressBurn(px); return true; }
        if (m_frameBox) { frameBoxPull(px, true); return true; }
        if (m_pencil) return pressInk(px, k);
        // Взяли на видео — стрелки двигают это, пока не увели курсор времени и не выбрали другое
        const auto took = [this](bool on) { m_heldOn = on ? std::optional(std::pair(m_timeline->picked(), m_player->cursor())) : std::nullopt; return on; };
        if (m_tab == Tab::Clean) { if (!m_take) return took(pressClean(px, k, false)); takeColor(px); return true; }
        return took(captionFirst(px) ? pressCaption(px, k) : !m_take && pressDecor(px, k) ? true : pressFrame(px, k));
    };
    m.pull = [this](const QPointF &px, Qt::KeyboardModifiers k) { if (m_burn) pullBurn(px); else if (m_frameBox) frameBoxPull(px, false); else if (m_pencil) pullInk(px, k); else if (m_tab == Tab::Clean) pullClean(px, k); else if (m_caption) pullCaption(px, k); else if (!pullDecor(px, k)) pullFrame(px, k); };
    m.drop = [this](const QPointF &px) { const bool took = m_heldOn.has_value(); if (m_burn) dropBurn(px); else if (m_frameBox) frameBoxDrop(px); else if (m_pencil) dropInk(px); else if (m_tab == Tab::Clean) dropClean(px); else if (m_caption) dropCaption(); else if (!dropDecor()) dropFrame(px); if (took) m_heldOn = std::pair(m_timeline->picked(), m_player->cursor()); };        // новая маска или нижняя под верхней выделяются только сейчас
    m.over = [this](const QPointF &px, Qt::KeyboardModifiers k) -> std::optional<QCursor> {
        if (m_burn) return overBurn(px);
        if (m_frameBox) return QCursor(Qt::CrossCursor);
        if (m_pencil) { overInk(px); return QCursor(m_penBar->eraser() ? Qt::BlankCursor : Qt::CrossCursor); }
        if (m_tab == Tab::Clean) return m_take ? QCursor(Qt::CrossCursor) : overClean(px, k);
        if (captionFirst(px)) return overCaption(px, k);
        if (m_captionOver) { m_captionOver = {}; showGrips(m_workspace->project()); }
        if (!m_take) if (const auto c = overDecor(px, k)) return c;
        return overFrame(px, k);
    };
    m.wheel = [this](double turn, Qt::KeyboardModifiers k) { if (!previewFull() || k & Qt::ControlModifier || m_player->zoom().k > 1) return false; fullWheel(turn); return true; };
    m.twice = [this](const QPointF &px) { if (previewFull()) { QTimer::singleShot(0, this, [this] { setPreviewFull(false); }); return true; } if (m_frameBox || m_burn || m_pencil || m_take || m_player->empty()) return false;
        if (m_tab == Tab::Clean ? twiceClean(px) : captionFirst(px) && twiceCaption(px)) return true;
        if (m_forming == Forming::Mesh && m_formed == core::kMark && markHit(px).what) { m_markPress.reset(); if (freeOfKnot(markHit(px))) addFormPoint(px); return true; }
        if (m_drawn || m_maskPen != CleanTab::Pen::None || m_forming != Forming::None || m_player->recording() || (m_tab != Tab::Clean && captionFirst(px))) return false;
        if (m_tab == Tab::Decor && m_decor && markHit(px).what) {              // по вотермарке — её текст, как у надписи
            QTimer::singleShot(0, this, [this] {
                if (m_panel[int(Panel::Right)].hidden) setPanelVisible(Panel::Right, true);
                m_decor->choose(DecorTab::What::Mark);
                m_decor->mark()->focusText();
            });
            return true;
        }
        QTimer::singleShot(0, this, [this] { setPreviewFull(true); });        // по пустому месту и по самому видео — во весь экран
        return true;
    };
    m.pressRight = [this](const QPointF &px, Qt::KeyboardModifiers k) { return !m_burn && !m_frameBox && !m_pencil && m_maskPen != CleanTab::Pen::None && pressClean(px, k, true); };
    m.menu = [this](const QPointF &px, const QPoint &global) {
        if (m_burn) { dropBurnBox(); return true; }
        if (stopFrameBox()) return true;
        if (m_pencil) { setPencil(false); return true; }
        if (m_tab == Tab::Clean ? !m_take && menuClean(px, global) : captionFirst(px) ? menuCaption(px, global) : menuDecor(px, global)) return true;
        if (m_player->empty()) return false;
        auto *menu = new Menu(this);
        menu->setAttribute(Qt::WA_DeleteOnClose);
        menu->set({readItem(), MenuItem::separator(), m_commands.item(QStringLiteral("save.frame"))});
        menu->popupAt(global);
        return true;
    };
    m.leave = [this] { leaveClean(); if (m_ring || m_markOver) { m_ring.reset(); m_markOver = false; showGrips(m_workspace->project()); } if (m_captionOver && !m_caption) { m_captionOver = {}; showGrips(m_workspace->project()); } };
    showPro();
}

// Панель реплики: те же связи, что у панели «Субтитров»
void MainWindow::makeCues() {
    ProCue *c = m_look;
    c->say = m_pro->say;
    c->onBind = [this](const char *title, const std::function<void(core::Project &)> &f, const char *said) { editBind(title, f, said); };
    auto *i = new ProPicture(m_pro->page(), m_settings, this);
    i->refuse = c->refuse;
    i->say = c->say;
    i->onEdit = m_pro->onEdit;
    i->onLive = m_pro->onLive;
    i->where = c->where;
    i->onDemoEnd = c->onDemoEnd;
    i->onHint = c->onHint;
    i->onBind = c->onBind;
    i->onReplace = [this](const core::Id &id) { replaceClip(id); };
    i->shapeOf = [this](const core::Id &media) { return shapeOf(media); };
    m_pro->pictures = i;
    linkPresets();
}

void MainWindow::knowShapes(std::function<void()> then) {
    auto all = std::make_shared<std::map<std::string, double>>();
    const core::Project &p = m_workspace->whole();
    p.each<core::Clip>([&](const core::Clip &c) {
        const auto m = p.get<core::Media>(c.media);
        if (!m || core::isCompound(*m) || (m->type != int(core::MediaType::Video) && m->type != int(core::MediaType::Image))) return;
        if (const auto i = m_shapes.find(m->path); i == m_shapes.end() || i->second <= 0) (*all)[m->path] = 0;
    });
    if (all->empty()) return then();
    report::background(this, [all] {
        for (auto &[path, shape] : *all) {
            media::Reader r;
            if (r.open(core::realPath(path)) == media::Fail::None && r.info().showHeight > 0) shape = double(r.info().showWidth) / r.info().showHeight;
        }
    }, [this, all, then] {
        for (const auto &[path, shape] : *all) if (shape > 0) m_shapes[path] = shape;
        then();
    });
}

core::FrameTools MainWindow::frameTools() {
    core::FrameTools t;
    t.shape = [this](const core::Id &media) {
        const auto m = m_workspace->whole().get<core::Media>(media);
        const auto i = m ? m_shapes.find(m->path) : m_shapes.end();
        return i == m_shapes.end() ? 0. : double(i->second);
    };
    t.wide = [fonts = letters::systemFonts()](const core::RichText &text, const core::CueStyle &s, int w, int h) { const auto f = letters::lay(text, s, w, h, *fonts).frame; return f.right - f.left; };
    return t;
}

void MainWindow::resizeFrame(int w, int h) {
    knowShapes([this, w, h, id = m_workspace->session().opened()] {
        if (m_workspace->session().opened() == id) m_workspace->editWhole(SettingsWindow::chosen(core::withFrame(m_workspace->whole(), w, h, frameTools()), true), tx("step.size"));
    });
}

double MainWindow::shapeOf(const core::Id &media) {
    const auto m = m_workspace->project().get<core::Media>(media);
    if (!m) return 0;
    if (core::isCompound(*m)) return double(m_workspace->project().settings()->width) / m_workspace->project().settings()->height;
    const auto i = m_shapes.find(m->path);
    if (i != m_shapes.end()) return i->second;
    m_shapes[m->path] = 0;                                     // уже спросили
    auto shape = std::make_shared<double>(0);
    report::background(this, [shape, path = m->path] {
        media::Reader r;
        if (r.open(core::realPath(path)) == media::Fail::None && r.info().showHeight > 0) *shape = double(r.info().showWidth) / r.info().showHeight;
    }, [this, shape, path = m->path] {
        if (*shape <= 0) return;
        m_shapes[path] = *shape;
        m_pro->shapesChanged();
        showDecor();
        showGrips(m_workspace->project());
    });
    return 0;
}

void MainWindow::showPro() {
    if (!m_pro) return;
    showDecor();
    showGrips(m_workspace->project());
}

// «Ставить точку при каждой правке»
void MainWindow::setEach(bool on) {
    m_autokey = on;
    m_timeline->strip()->setKeys(on);
    showWorks();
    m_pro->refresh();
    if (m_look) m_look->refresh();
}

// Чья рамка: одно выбранное видео или одна картинка на вкладке «Видео и картинки»
core::Id MainWindow::gripClip() const {
    if (m_pencil) return {};
    if (m_tab != Tab::Decor || !m_decor || m_decor->what() != DecorTab::What::Clips) return {};
    // Взяли мышью — рамка у него, даже если вместе с ним выделено соединённое
    if (m_gripOf && m_timeline->picked().contains(m_gripOf)) if (const auto c = m_workspace->project().get<core::Clip>(m_gripOf))
        if (const auto t = m_workspace->project().get<core::Track>(c->track); t && (t->type == int(core::TrackType::Video) || t->type == int(core::TrackType::Image))) return m_gripOf;
    if (m_pro->clips().size() == 1) return m_pro->clips().front();
    if (m_pro->clips().empty() && m_pro->images().size() == 1) return m_pro->images().front();
    return {};
}

std::vector<core::Id> MainWindow::alongside(const core::Project &p, const core::Id &id) {
    std::vector<core::Id> r;
    const auto typeOf = [&](const core::Id &x) { const auto c = p.get<core::Clip>(x); const auto t = c ? p.get<core::Track>(c->track) : nullptr; return t ? t->type : -1; };
    const int type = id ? typeOf(id) : int(core::TrackType::Image);
    const std::int64_t at = m_player->place();
    if (type == int(core::TrackType::Video) || type == int(core::TrackType::Image)) for (const core::Id &x : m_timeline->picked()) {
        const auto c = x == id ? nullptr : p.get<core::Clip>(x);
        if (!c || at < c->start || at >= c->start + c->length || typeOf(x) != type) continue;       // сначала время: выделен бывает весь ролик
        const auto t = p.get<core::Track>(c->track);
        if (t->visible && !t->locked) r.push_back(x);
    }
    return r;
}

// Рамка — пока клип видно
std::optional<core::FrameBox> MainWindow::gripBox(const core::Project &p) {
    const core::Id id = gripClip();
    if (!id || previewFull() || m_player->recording()) return {};
    const auto c = p.get<core::Clip>(id);
    const auto t = c ? p.get<core::Track>(c->track) : nullptr;
    const std::int64_t at = m_player->place();
    if (!t || !t->visible || t->locked || at < c->start || at >= c->start + c->length) return {};
    return clipBox(p, *c, at);
}

// У картинки с углами или сеткой рамка — вокруг того, что видно
std::optional<core::FrameBox> MainWindow::clipBox(const core::Project &p, const core::Clip &c, std::int64_t at) {
    const double shape = shapeOf(c.media);
    const core::Ride ride = core::rideNow(p, c.bind, at);
    if (shape <= 0 || ride.flat()) return {};
    const auto t = p.get<core::Track>(c.track);
    const bool formed = t && t->type == int(core::TrackType::Image) && core::decorated(c);
    return core::carried(formed ? letters::pictureForm(p, c, shape, at).box() : core::frameBox(*p.settings(), core::placementAt(c, at), shape), ride);
}

void MainWindow::showGrips(const core::Project &p) {
    if (previewFull()) return m_player->setGrips({});         // на весь экран — только ролик
    checkForming(p);
    std::optional<engine::PreviewScene::Grips> g;
    if (const auto b = m_pro ? gripBox(p) : std::nullopt) {
        g = engine::PreviewScene::Grips{*b, *p.settings(), {}, {}};
        if (m_press && m_press->drag) { g->lineX = m_press->drag->lineX(); g->lineY = m_press->drag->lineY(); }
    }
    // Выделено несколько — рамки у всех, ручки у той, которую взяли последней
    if (m_pro && m_tab == Tab::Decor && !previewFull() && !m_player->recording() && !m_pencil && m_forming == Forming::None)
        for (const core::Id &id : alongside(p, g ? gripClip() : core::Id())) if (const auto c = p.get<core::Clip>(id)) if (const auto b = clipBox(p, *c, m_player->place())) {
            if (!g) { g = engine::PreviewScene::Grips{{}, *p.settings(), {}, {}}; g->handles = false; }
            g->more.push_back(*b);
        }
    if (m_forming != Forming::None && p.get<core::Clip>(m_formed)) {
        g = engine::PreviewScene::Grips{{}, *p.settings(), {}, {}};
        g->handles = false;
        formGrips(p, *g);
    }
    if (!g && captionTab() && m_look) {
        engine::PreviewScene::Grips c{{}, *p.settings(), {}, {}};
        captionGrips(p, c);
        if (c.handles || !c.more.empty() || !c.pins.empty()) g = c;
    }
    decorGrips(p, g);
    if (!m_pencil) cleanGrips(p, g);
    if (m_frameBox && (m_player->empty() || m_player->recording())) { m_frameBox.reset(); m_preview->unsetCursor(); showHint(); }
    if (m_frameBox) {                              // обводят место с текстом: чужие ручки не мешают
        g = engine::PreviewScene::Grips{{}, *p.settings(), {}, {}};
        g->handles = false;
        if (m_frameBox->from) {
            const core::Spot a = *m_frameBox->from, b = *m_frameBox->to;
            g->draft.closed = true;
            g->draft.line = {a, {b.x, a.y}, b, {a.x, b.y}};
        } else g.reset();
    }
    if (m_burn) {                                  // синим — где искать вшитые субтитры
        g = engine::PreviewScene::Grips{{}, *p.settings(), {}, {}};
        g->handles = false;
        if (const auto f = burnField()) g->field = {{f->x0 * g->frame.width, f->y0 * g->frame.height, f->x1 * g->frame.width, f->y1 * g->frame.height}, f == m_burnBox};
        else g.reset();
    }
    m_player->setGrips(g);
}

core::GripHit MainWindow::gripAt(const core::FrameBox &b, const QPointF &px) const {
    const double k = m_preview->devicePixelRatioF();
    const QSize s = m_player->pixels();
    return core::gripHit(core::boxInView(b, *m_workspace->project().settings(), m_player->frameRect(), s.width(), s.height(), engine::PreviewScene::kGripInset * k), s.width(), s.height(), px.x(), px.y(), kReach * k, engine::PreviewScene::kTurnFar * k);
}

// По маленькой копии: она читается в стороне, а пока её нет, картинка считается сплошной
bool MainWindow::seeThrough(const core::Project &p, const core::Clip &c, std::int64_t at, const QPointF &px) {
    const auto m = p.get<core::Media>(c.media);
    const double shape = shapeOf(c.media);
    if (!m || m->type != int(core::MediaType::Image) || !m_decor || shape <= 0) return false;
    const QImage i = m_decor->pictures().get(*m, 256);
    if (i.isNull() || !i.hasAlphaChannel()) return false;
    const core::Ride ride = core::rideNow(p, c.bind, at);
    const core::Rect f = m_player->frameRect();
    if (ride.flat() || f.w <= 0) return false;
    const core::Spot q = ride.back({(px.x() - f.x) * p.settings()->width / f.w, (px.y() - f.y) * p.settings()->height / f.h});
    const core::Placement z = core::placementAt(c, core::Grid(p).snap(at));
    double u = 0, v = 0;
    if (!letters::pictureForm(p, c, shape, at).at(q.x, q.y, u, v)) return false;
    const int x = int((z.left + std::clamp(u, 0., 1.) * (1 - z.left - z.right)) * i.width()), y = int((z.top + std::clamp(v, 0., 1.) * (1 - z.top - z.bottom)) * i.height());
    // Рядом с краем — ещё сама картинка: в тонкое иначе не попасть
    for (int b = std::max(0, y - 2); b <= std::min(i.height() - 1, y + 2); ++b) for (int a = std::max(0, x - 2); a <= std::min(i.width() - 1, x + 2); ++a) if (qAlpha(i.pixel(a, b)) > 20) return false;
    return true;
}

// Верхнее видео или картинка под мышью; пусто — нет
core::Id MainWindow::clipUnder(const QPointF &px) {
    const core::Project &p = m_workspace->project();
    const std::int64_t at = m_player->place();
    const auto all = core::layersAt(p, at);
    for (auto i = all.rbegin(); i != all.rend(); ++i) {
        const auto t = p.get<core::Track>(i->clip->track);
        const auto box = clipBox(p, *i->clip, at);
        if (!t || !box || t->locked || !gripAt(*box, px).what || seeThrough(p, *i->clip, at, px)) continue;
        if (!t->locked) return i->clip->id;
    }
    return {};
}

// Ctrl над углом выбранной картинки: дальше его тянут отдельно от остальных
bool MainWindow::leanable(Qt::KeyboardModifiers k) const {
    const auto c = k & Qt::ControlModifier ? m_workspace->project().get<core::Clip>(gripClip()) : nullptr;
    const auto t = c ? m_workspace->project().get<core::Track>(c->track) : nullptr;
    return t && t->type == int(core::TrackType::Image) && !t->locked;
}

bool MainWindow::pressFrame(const QPointF &px, Qt::KeyboardModifiers k) {
    if (m_take) { takeColor(px); return true; }
    if (m_tab != Tab::Decor || previewFull() || m_player->empty() || m_player->recording()) return false;
    core::GripHit hit;
    if (const auto b = gripBox(m_workspace->project())) hit = gripAt(*b, px);
    const bool mine = hit.what;
    if (m_forming != Forming::None && mine) hit = {core::GripHit::Body, -1};       // пока тянут форму, рамка только переносит
    if (!mine) {
        const core::Id id = clipUnder(px);
        m_gripOf = id;
        // Взяли одну из выделенных — остальные остаются выделены и едут вместе
        const bool among = id && m_timeline->picked().contains(id) && !alongside(m_workspace->project(), id).empty();
        m_gripping = true;
        if (among) m_timeline->setPicked(m_timeline->picked(), id);
        else m_timeline->setPicked(id ? m_timeline->unit(id) : core::Picked{});
        m_gripping = false;
        if (among) showGrips(m_workspace->project());
        if (!id) return false;
        // Видео первым щелчком только выбирается: иначе его легко сдвинуть нечаянно
        const auto c = m_workspace->project().get<core::Clip>(id);
        const auto t = m_workspace->project().get<core::Track>(c->track);
        if (t->type == int(core::TrackType::Video)) {
            if (among) m_press = FramePress{px, {}, true, nullptr};      // отпустили, не потянув, — останется одно
            return true;
        }
        if (gripBox(m_workspace->project())) hit = {core::GripHit::Body, -1};
    }
    if (mine && hit.what == core::GripHit::Corner && leanable(k)) {         // угол перспективы без особого режима, как у надписи
        if (m_player->playing()) m_player->pause();
        m_caption.emplace(CaptionPress{px, gripClip(), {letters::CaptionHit::Lean, hit.corner}, false, nullptr, nullptr});
        return true;
    }
    m_press = FramePress{px, hit, hit.what == core::GripHit::Body && (mine || !alongside(m_workspace->project(), gripClip()).empty()), nullptr};
    return true;
}

void MainWindow::pullFrame(const QPointF &px, Qt::KeyboardModifiers k) {
    if (!m_press || !m_press->hit.what) return;
    const core::Rect f = m_player->frameRect();
    const core::Project &p = m_workspace->project();
    const auto inFrame = [&](const QPointF &q) { return QPointF((q.x() - f.x) * p.settings()->width / f.w, (q.y() - f.y) * p.settings()->height / f.h); };
    if (!m_press->drag) {
        if ((px - m_press->px).manhattanLength() < 4 * m_preview->devicePixelRatioF()) return;
        if (m_voice->refuse()) { m_press.reset(); return; }
        if (m_player->playing()) m_player->pause();
        const auto b = gripBox(p);
        if (!b) { m_press.reset(); return; }
        const QPointF q = inFrame(m_press->px);
        const core::Id id = gripClip();
        m_press->drag = std::make_unique<core::PlaceDrag>(p, id, m_press->hit, shapeOf(p.get<core::Clip>(id)->media), q.x(), q.y(), m_player->place(), m_autokey, m_press->hit.what == core::GripHit::Body ? alongside(p, id) : std::vector<core::Id>());
    }
    const QPointF q = inFrame(px);
    const core::Project &now = m_press->drag->to({q.x(), q.y(), bool(k & Qt::ShiftModifier), optionOn(m_settings, "magnet") != bool(k & Qt::ControlModifier)});
    m_player->showLive(now, m_player->cursor());
    if (restPanel()) return showGrips(now);
    m_pro->show(now, m_timeline->picked(), m_player->place());
    m_decor->show(now, m_timeline->picked(), m_timeline->taken(), m_player->place());
    showGrips(now);
}

void MainWindow::dropFrame(const QPointF &px) {
    auto press = std::exchange(m_press, {});
    if (!press) return;
    if (!press->drag) {                                        // щелчок внутри выбранного: берётся то, что сверху
        if (press->click) if (const core::Id id = clipUnder(px); id && (!(id == gripClip()) || !alongside(m_workspace->project(), id).empty())) { m_gripOf = id; m_gripping = true; m_timeline->setPicked(m_timeline->unit(id)); m_gripping = false; showGrips(m_workspace->project()); }
        return;
    }
    const core::Id id = gripClip();
    const auto was = m_workspace->project().get<core::Clip>(id), now = press->drag->now().get<core::Clip>(id);
    const std::int64_t at = m_player->place();
    if (!was || !now || core::placementAt(*was, at) == core::placementAt(*now, at)) { m_player->showLive(m_workspace->project(), m_player->cursor()); showDecor(); return showPro(); }
    using H = core::GripHit;
    const auto lane = m_workspace->project().get<core::Track>(was->track);
    const bool picture = lane && lane->type == int(core::TrackType::Image);
    if (!m_workspace->edit(press->drag->now(), tx(press->hit.what == H::Corner ? (picture ? "step.picture.size" : "step.video.size") : press->hit.what == H::Turn ? (picture ? "step.picture.turn" : "step.video.turn") : picture ? "step.picture.place" : "step.video.place"))) { showPro(); showDecor(); }
}

// Видео и картинки из выделения — на dx, dy; pictures — двигались только картинки
bool MainWindow::shiftClips(core::Project &p, int dx, int dy, bool &pictures) {
    const std::int64_t at = m_player->place();
    bool any = false;
    pictures = true;
    for (const core::Id &id : m_timeline->picked()) {
        const auto c = p.get<core::Clip>(id);
        const auto t = c ? p.get<core::Track>(c->track) : nullptr;
        if (!t || t->locked || !t->visible || at < c->start || at >= c->start + c->length) continue;
        if (t->type != int(core::TrackType::Image) && t->type != int(core::TrackType::Video)) continue;
        pictures = pictures && t->type == int(core::TrackType::Image);
        const core::Placement now = core::placementAt(*c, at);
        core::changePlace(p, id, "place", {{now.x + dx, now.y + dy}, {}}, at, m_autokey);
        any = true;
    }
    return any;
}

bool MainWindow::nudgeClip(int dx, int dy, bool repeat) {
    if (m_tab != Tab::Decor || previewFull() || m_player->empty() || m_player->recording()) return false;
    core::Project p = m_workspace->project();
    bool picture = true;
    const bool any = shiftClips(p, dx, dy, picture);
    if (!any || m_voice->refuse()) return any;
    if (m_player->playing()) m_player->pause();
    if (!repeat) ++m_nudge;
    m_workspace->edit(std::move(p), tx(picture ? "step.picture.place" : "step.video.place"), QStringLiteral("nudge clip %1").arg(m_nudge));
    return true;
}

bool MainWindow::nudgeMark(int dx, int dy, bool repeat) {
    if (m_tab != Tab::Decor || !m_decor || m_decor->what() != DecorTab::What::Mark || previewFull() || m_player->empty()) return false;
    core::Project p = m_workspace->project();
    core::WaterMark w = core::markOf(p);
    if (!w.on || w.text.empty()) return false;
    if (const auto lane = p.get<core::Track>(core::kMarkTrack); lane && lane->locked) return false;
    if (w.corners) { m_hint->flash(tx("mark.moves.itself"), 5000); return true; }      // «Из угла в угол»: место выбирает программа
    if (m_voice->refuse()) return true;
    w.style.side += dx;
    w.style.offset += w.style.edge == core::CueStyle::Bottom ? -dy : dy;
    core::setMark(p, w);
    if (!repeat) ++m_nudge;
    m_workspace->edit(std::move(p), tx("step.mark.place"), QStringLiteral("nudge mark %1").arg(m_nudge));
    return true;
}

bool MainWindow::cancelFrame() {
    if (stopFrameBox()) return true;
    if (m_take) { stopTake(); return true; }
    if (cancelCaption() || cancelDecor() || cancelClean()) return true;
    auto press = std::exchange(m_press, {});
    if (!press || !press->drag) return false;
    m_player->showLive(m_workspace->project(), m_player->cursor());
    showPro();
    showDecor();
    return true;
}

std::optional<QCursor> MainWindow::overFrame(const QPointF &px, Qt::KeyboardModifiers k) {
    if (m_take) return QCursor(Qt::CrossCursor);
    const auto b = gripBox(m_workspace->project());
    if (!b) return {};
    const core::GripHit h = gripAt(*b, px);
    if (h.what == core::GripHit::Turn) return turnCursor();
    if (h.what == core::GripHit::Body) return QCursor(Qt::SizeAllCursor);
    if (h.what != core::GripHit::Corner) return {};
    if (leanable(k)) return QCursor(Qt::CrossCursor);
    // Куда смотрит угол на экране: у повёрнутого видео — по-своему
    const core::Way way = core::cornerWay({b->x[0], b->x[1], b->x[2], b->x[3]}, {b->y[0], b->y[1], b->y[2], b->y[3]}, h.corner);
    const double a = std::remainder(std::atan2(way.y, way.x) * 180 / 3.14159265358979, 180);
    return QCursor(std::abs(a) < 22.5 || std::abs(a) > 67.5 ? (std::abs(a) < 22.5 ? Qt::SizeHorCursor : Qt::SizeVerCursor) : a > 0 ? Qt::SizeFDiagCursor : Qt::SizeBDiagCursor);
}

void MainWindow::changePace(const std::vector<core::Id> &clips, const ProTab::Change &f, bool drop, const QString &merge) {
    const core::Project &p = m_workspace->project();
    bool same = true;
    for (const core::Id &id : clips) if (const auto c = p.get<core::Clip>(id)) {
        const core::Pace a = core::paceOf(*c);
        core::Pace b = a;
        f(b);
        same = same && a.speed.num * b.speed.den == b.speed.num * a.speed.den && a.reversed == b.reversed && a.keepPitch == b.keepPitch;
    }
    if (drop && same) return;
    core::Paced r = core::repace(p, clips, f, m_timeline->paceRules());
    const std::int64_t to = r.moved(m_player->cursor());
    if (!drop) { m_player->showLive(r.project, to); return showGrips(r.project); }
    if (!m_workspace->edit(std::move(r.project), tx("step.video.speed"), merge)) return showPro();
    if (to != m_player->cursor() && !m_player->playing()) m_player->go(to, false);     // тот же кадр
}

void MainWindow::replaceClip(const core::Id &clip) {
    const auto c = m_workspace->project().get<core::Clip>(clip);
    const auto old = c ? m_workspace->project().get<core::Media>(c->media) : nullptr;
    if (!old) return;
    const auto whole = old->source ? m_workspace->project().get<core::Media>(old->source) : nullptr;       // фон убран — папка исходной картинки
    const auto from = whole ? whole : old;
    const QString file = pickReplace(QString::fromStdString(core::toUtf8(core::realPath(from->path))));
    if (file.isEmpty()) return;
    auto got = std::make_shared<fileimport::Probed>();
    report::background(this, [got, file] { *got = fileimport::probe(file); }, [this, got, file, clip, type = old->type, id = m_workspace->session().opened()] {
        if (!(m_workspace->session().opened() == id)) return;
        if (got->fail != media::Fail::None || !got->layers.empty() || got->file.media.type != type) {
            m_messages->show(core::MessageKind::Error, tx("missing.wrong").arg(QFileInfo(file).fileName()), got->fail != media::Fail::None ? fileimport::reason(*got) : tx(type == int(core::MediaType::Image) ? "pro.replace.wrong.picture" : "pro.replace.wrong"));
            return;
        }
        if (got->file.height > 0) m_shapes[got->file.media.path] = double(got->file.width) / got->file.height;
        m_voice->later([this, got, clip] {
            core::Project p = m_workspace->project();
            std::map<core::Id, core::Edits> redo;
            if (!core::replaceFile(p, clip, got->file, &redo)) return;
            if (redo.empty()) { m_workspace->edit(std::move(p), tx(got->file.media.type == int(core::MediaType::Image) ? "step.picture.replace" : "step.video.replace")); return; }
            // Разовые эффекты — по новому звуку; ставится всё вместе, когда он готов
            struct Out { core::Project was, now; bool good = true; };
            auto out = std::make_shared<Out>(Out{m_workspace->project(), std::move(p)});
            TaskSpec s;
            s.kind = "one";
            s.text = {tx("step.video.replace"), tx("one.note"), tx("pro.replace.stop"), tx("pro.replace.stop.text"), tx("pro.replace.busy"), tx("fit.busy.text"), {}};
            s.work = [out, redo, store = m_player->edits()](TaskControl &t) {
                for (const auto &[id, steps] : redo) {
                    core::Clip k = *out->now.get<core::Clip>(id);
                    const auto m = out->now.get<core::Media>(k.media);
                    for (std::size_t i = 0; i < steps.size() && !t.stopped(); ++i) {
                        const core::EditStep e = core::refit(k, steps[i]);
                        if (e.to <= e.from) continue;          // этого места в новом файле нет
                        using R = sound::EditMade::Result;
                        const sound::EditMade made = sound::makeEdit(*m, k, e, *store, t.stop(), [&](double v) { t.part((double(i) + v) / double(steps.size())); });
                        if (made.result == R::Done) { if (const auto n = core::withEdit(k, k, made.step)) k = *n; }
                        else if (made.result != R::Nothing && made.result != R::Silent) { out->good = false; return; }
                    }
                    out->now.put(k);
                }
            };
            s.done = [this, out, id = m_workspace->session().opened(), state = m_workspace->session().doc.state().id()](bool stopped) {
                if (stopped || !(m_workspace->session().opened() == id)) return;
                if (!out->good) { m_messages->show(core::MessageKind::Error, tx("pro.replace.failed")); return; }
                if (m_workspace->session().doc.state().id() != state) { m_messages->show(core::MessageKind::Info, tx("pro.replace.changed"), tx("pro.replace.changed.text")); return; }
                m_voice->later([this, out] { m_workspace->edit(std::move(out->now), tx("step.video.replace")); });
            };
            m_tasks->start(std::move(s));
        });
    });
}

void MainWindow::keyHere() {
    if (m_voice->refuse()) return;
    core::Project p = m_workspace->project();
    const std::int64_t at = m_player->place();
    bool any = false, on = false, cues = false, masks = false;
    for (const core::Id &id : m_timeline->picked()) {
        if (const auto c = p.get<core::Cue>(id)) {
            const auto t = p.get<core::Track>(c->track);
            if (!t || t->locked) continue;
            cues = true;
            on = on || (at >= c->start && at <= c->end);
            any = core::keyHere(p, id, at) || any;
            continue;
        }
        if (const auto m = p.get<core::Mask>(id)) {
            const auto t = p.get<core::Track>(m->track);
            if (!t || t->locked) continue;
            masks = true;
            on = on || (at >= m->start && at <= m->end);
            any = core::keyHere(p, id, at) || any;
            continue;
        }
        const auto c = p.get<core::Clip>(id);
        const auto t = c ? p.get<core::Track>(c->track) : nullptr;
        if (!t || t->locked || t->type == int(core::TrackType::Audio)) continue;
        on = on || (at >= c->start && at < c->start + c->length);
        any = core::keyHere(p, id, at) || any;
    }
    if (any) m_workspace->edit(std::move(p), tx("step.key"));
    else if (on) m_messages->show(core::MessageKind::Info, tx("key.there"), tx("key.there.text"));
    else m_messages->show(core::MessageKind::Info, tx(masks ? "mask.key.away" : cues ? "cue.key.away" : "pro.key.away"), tx(masks ? "mask.key.away.text" : cues ? "cue.key.away.text" : "pro.key.away.text"));
}

void MainWindow::stopTake() {
    m_take.reset();
    m_preview->unsetCursor();
    showHint();
}

void MainWindow::takeColor(const QPointF &px) {
    const Take take = *m_take;
    stopTake();
    if (take.mask) return takeMaskColor(px);
    const core::Project p = m_workspace->project();
    const core::Rect f = m_player->frameRect();
    const double x = (px.x() - f.x) * p.settings()->width / f.w, y = (px.y() - f.y) * p.settings()->height / f.h;
    const std::int64_t at = m_player->place();
    const auto card = m_player->stage().baker()->card();
    if (!card) return;
    auto color = std::make_shared<std::optional<core::Rgb>>();
    report::background(this, [color, p, take, at, x, y, card = *card, &indexes = m_player->stage().indexes()] { *color = player::colorAt(indexes, card, p, take.clip, take.effect, at, x, y); }, [this, color, take, at, id = m_workspace->session().opened()] {
        if (!(m_workspace->session().opened() == id)) return;
        if (!*color) { m_messages->show(core::MessageKind::Info, tx("vfx.take.failed")); return; }
        m_voice->later([this, color, take, at] {
            core::Project q = m_workspace->project();
            const auto c = q.get<core::Clip>(take.clip);
            if (!c || std::none_of(c->effects.begin(), c->effects.end(), [&](const core::Effect &e) { return e.id == take.effect; })) return;
            const core::Rgb &k = **color;
            core::changePlace(q, take.clip, core::effectRow(take.effect, "color"), {{k[0], k[1], k[2]}, {}}, at, m_autokey);
            m_workspace->edit(std::move(q), tx("step.fx.set"));
        });
    });
}

void MainWindow::askCube(std::function<void(const core::Media &)> done) {
    const QString file = pickCube();
    if (file.isEmpty()) return;
    m_settings.set(QStringLiteral("cubeFolder"), QFileInfo(file).path());
    struct Got { core::Media media; bool good = false; };
    auto got = std::make_shared<Got>();
    report::background(this, [got, file] {
        const std::filesystem::path path = file.toStdWString();
        got->media.type = int(core::MediaType::Cube);
        got->media.path = core::toUtf8(path);
        std::error_code ec;
        got->media.size = std::int64_t(std::filesystem::file_size(path, ec));
        if (ec || got->media.size > 64 << 20) return;          // самая большая таблица, 65 точек, — около 8 МБ
        got->media.print = core::printOf(path);
        std::ifstream in(path, std::ios::binary);
        const std::string text((std::istreambuf_iterator<char>(in)), {});
        core::Cube cube;
        got->good = core::parseCube(text, cube);
    }, [this, got, file, done = std::move(done), id = m_workspace->session().opened()] {
        if (!(m_workspace->session().opened() == id)) return;
        if (!got->good) { m_messages->show(core::MessageKind::Error, QFileInfo(file).fileName(), tx("vfx.cube.bad")); return; }
        // Тот же файл уже в проекте — берётся он
        got->media.id = core::Id::make();
        m_workspace->project().each<core::Media>([&](const core::Media &m) { if (m.type == got->media.type && m.path == got->media.path && m.print == got->media.print) got->media = m; });
        done(got->media);
    });
}
