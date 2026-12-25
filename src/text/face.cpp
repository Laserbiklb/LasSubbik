#include "face.h"
#include <algorithm>
#include <cmath>
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_MULTIPLE_MASTERS_H
#include FT_OUTLINE_H
#include FT_TRUETYPE_TABLES_H
#include <hb.h>
#include <hb-ot.h>
#include "richtext.h"

namespace letters {
namespace {
double cut(double v) { return std::floor(v * 64 + 1e-6) / 64; }            // как Windows и Qt: до 1/64 вниз

struct Library {
    FT_Library ft = nullptr;
    std::mutex lock;
    Library() { FT_Init_FreeType(&ft); }
};
Library &library() { static Library l; return l; }                         // живёт до конца программы

struct Taker { Contours *to; Point last; };
Point at(const FT_Vector *v) { return {double(v->x), -double(v->y)}; }
}  // namespace

void Contours::add(const Contours &c, double k, double x, double y) {
    kinds.insert(kinds.end(), c.kinds.begin(), c.kinds.end());
    points.reserve(points.size() + c.points.size());
    for (const Point &p : c.points) points.push_back({p.x * k + x, p.y * k + y});
}
void Contours::box(double x, double y, double w, double h) {
    kinds.insert(kinds.end(), {Move, Line, Line, Line});
    points.insert(points.end(), {{x, y}, {x + w, y}, {x + w, y + h}, {x, y + h}});
}

Bounds boundsOf(const Contours &c) {
    Bounds b{1e300, 1e300, -1e300, -1e300};
    const auto take = [&](const Point &p) { b.left = std::min(b.left, p.x); b.right = std::max(b.right, p.x); b.top = std::min(b.top, p.y); b.bottom = std::max(b.bottom, p.y); };
    std::size_t i = 0;
    Point last;
    for (const Contours::Kind k : c.kinds) {
        const Point *p = &c.points[i];
        if (k <= Contours::Line) { take(p[0]); last = p[0]; ++i; continue; }
        // Крайние места кривой — там, где производная ноль
        const auto on = [&](double t) {
            const double u = 1 - t;
            if (k == Contours::Quad) return Point{u * u * last.x + 2 * u * t * p[0].x + t * t * p[1].x, u * u * last.y + 2 * u * t * p[0].y + t * t * p[1].y};
            return Point{u * u * u * last.x + 3 * u * u * t * p[0].x + 3 * u * t * t * p[1].x + t * t * t * p[2].x, u * u * u * last.y + 3 * u * u * t * p[0].y + 3 * u * t * t * p[1].y + t * t * t * p[2].y};
        };
        for (const double Point::*axis : {&Point::x, &Point::y}) {
            const double a = last.*axis, q = p[0].*axis, r = p[1].*axis;
            const auto root = [&](double t) { if (t > 0 && t < 1) take(on(t)); };
            if (k == Contours::Quad) { if (const double d = a - 2 * q + r; std::abs(d) > 1e-12) root((a - q) / d); continue; }
            const double z = p[2].*axis, A = -a + 3 * q - 3 * r + z, B = 2 * (a - 2 * q + r), C = q - a;
            if (std::abs(A) < 1e-12) { if (std::abs(B) > 1e-12) root(-C / B); continue; }
            if (const double D = B * B - 4 * A * C; D >= 0) { root((-B + std::sqrt(D)) / (2 * A)); root((-B - std::sqrt(D)) / (2 * A)); }
        }
        const int n = k == Contours::Quad ? 2 : 3;
        last = p[n - 1];
        take(last);
        i += std::size_t(n);
    }
    return c.points.empty() ? Bounds{} : b;
}

struct Face::Impl {
    hb_blob_t *blob = nullptr;
    hb_face_t *face = nullptr;
    hb_font_t *font = nullptr;
    FT_Face ft = nullptr;
    int upm = 1000;
    double up = 0, down = 0, gap = 0, thick = 0;   // в единицах шрифта
    mutable std::map<std::uint32_t, std::shared_ptr<const Contours>> ready;
    ~Impl() {
        { std::lock_guard g(library().lock); if (ft) FT_Done_Face(ft); }
        hb_font_destroy(font);
        hb_face_destroy(face);
        hb_blob_destroy(blob);
    }
};
Face::~Face() = default;

std::shared_ptr<const Face> Face::open(const FontFile &f, bool copy) {
    std::shared_ptr<Face> r(new Face);
    r->m_file = f;
    r->m = std::make_unique<Impl>();
    Impl &m = *r->m;
    m.blob = hb_blob_create_from_file_or_fail(f.path.c_str());
    if (m.blob && copy) { hb_blob_t *own = hb_blob_copy_writable_or_fail(m.blob); hb_blob_destroy(m.blob); m.blob = own; }
    if (!m.blob) return {};
    unsigned size = 0;
    const char *data = hb_blob_get_data(m.blob, &size);
    {
        std::lock_guard g(library().lock);
        if (!size || FT_New_Memory_Face(library().ft, reinterpret_cast<const FT_Byte *>(data), FT_Long(size), f.index, &m.ft) || !FT_IS_SCALABLE(m.ft)) return {};
        if (!f.axes.empty()) {
            FT_MM_Var *v = nullptr;
            if (!FT_Get_MM_Var(m.ft, &v)) {
                std::vector<FT_Fixed> to(v->num_axis);
                for (FT_UInt i = 0; i < v->num_axis; ++i) {
                    to[i] = v->axis[i].def;
                    for (const auto &[tag, value] : f.axes) if (tag == v->axis[i].tag) to[i] = FT_Fixed(std::lround(value * 65536));
                }
                FT_Set_Var_Design_Coordinates(m.ft, FT_UInt(to.size()), to.data());
                FT_Done_MM_Var(library().ft, v);
            }
        }
    }
    m.face = hb_face_create(m.blob, unsigned(f.index));
    m.upm = std::max(1, int(hb_face_get_upem(m.face)));
    m.font = hb_font_create(m.face);
    hb_font_set_scale(m.font, m.upm, m.upm);
    if (!f.axes.empty()) {
        std::vector<hb_variation_t> v;
        for (const auto &[tag, value] : f.axes) v.push_back({tag, value});
        hb_font_set_variations(m.font, v.data(), unsigned(v.size()));
    }
    // Мерки — как у Windows: USE_TYPO_METRICS или win; таблицы нет — hhea
    if (const auto *o = static_cast<const TT_OS2 *>(FT_Get_Sfnt_Table(m.ft, FT_SFNT_OS2)); o && o->version != 0xFFFF && (o->usWinAscent || o->usWinDescent)) {
        if (o->fsSelection & 128) { m.up = o->sTypoAscender; m.down = -o->sTypoDescender; m.gap = std::max<int>(0, o->sTypoLineGap); }
        else { m.up = o->usWinAscent; m.down = o->usWinDescent; }
    } else { m.up = m.ft->ascender; m.down = -m.ft->descender; }
    m.thick = m.ft->underline_thickness > 0 ? m.ft->underline_thickness : m.upm / 20.;
    return r;
}

Metrics Face::metrics(double px) const {
    const double k = px / m->upm;
    Metrics r;
    r.up = cut(m->up * k);
    r.down = cut(m->down * k);
    r.gap = cut(m->gap * k);
    r.thick = std::max(1., cut(m->thick * k));
    r.under = cut(r.thick / 3 + .5);
    r.strike = r.up / 3;
    return r;
}

bool Face::has(char32_t c) const { hb_codepoint_t g = 0; return hb_font_get_nominal_glyph(m->font, c, &g) && g; }

std::vector<Placed> Face::shape(std::u32string_view s, double px, bool ligatures) const {
    std::vector<Placed> r;
    const double k = px / m->upm, wider = m_file.boldened ? std::round(m->upm / 50.) : 0;
    hb_buffer_t *b = hb_buffer_create();
    for (std::size_t i = 0; i < s.size();) {
        // Кусок одной письменности: общие знаки идут за соседями
        hb_unicode_funcs_t *u = hb_unicode_funcs_get_default();
        const auto kind = [&](char32_t c) { const hb_script_t x = hb_unicode_script(u, c); return x == HB_SCRIPT_COMMON || x == HB_SCRIPT_INHERITED || x == HB_SCRIPT_UNKNOWN ? HB_SCRIPT_INVALID : x; };
        hb_script_t script = HB_SCRIPT_INVALID;
        std::size_t e = i;
        for (; e < s.size(); ++e) { const hb_script_t x = kind(s[e]); if (x == HB_SCRIPT_INVALID) continue; if (script == HB_SCRIPT_INVALID) script = x; else if (x != script) break; }
        hb_buffer_reset(b);
        hb_buffer_add_utf32(b, reinterpret_cast<const std::uint32_t *>(s.data()), int(s.size()), unsigned(i), int(e - i));
        hb_buffer_set_direction(b, HB_DIRECTION_LTR);          // справа налево не поддерживается
        hb_buffer_set_script(b, script == HB_SCRIPT_INVALID ? HB_SCRIPT_LATIN : script);
        hb_buffer_set_language(b, hb_language_from_string("ru", -1));
        hb_buffer_set_cluster_level(b, HB_BUFFER_CLUSTER_LEVEL_MONOTONE_CHARACTERS);
        hb_feature_t off[4];
        for (int n = 0; n < 4; ++n) hb_feature_from_string(n == 0 ? "liga=0" : n == 1 ? "clig=0" : n == 2 ? "dlig=0" : "hlig=0", -1, &off[n]);
        hb_shape(m->font, b, off, ligatures ? 0 : 4);
        unsigned n = 0;
        const hb_glyph_info_t *g = hb_buffer_get_glyph_infos(b, &n);
        const hb_glyph_position_t *p = hb_buffer_get_glyph_positions(b, &n);
        for (unsigned j = 0; j < n; ++j) {
            // Ширина буквы отбрасывается до 1/64 отдельно от сближения с соседом
            const double own = hb_font_get_glyph_h_advance(m->font, g[j].codepoint);
            const bool blank = own > 0 && core::isSpace(s[std::min<std::size_t>(g[j].cluster, s.size() - 1)]);
            const double wide = p[j].x_advance ? cut((own + (blank ? 0 : wider)) * k) + std::round((p[j].x_advance - own) * k * 64) / 64 : 0;
            r.push_back({g[j].codepoint, g[j].cluster, wide, p[j].x_offset * k, -p[j].y_offset * k});
        }
        i = e;
    }
    hb_buffer_destroy(b);
    return r;
}

std::shared_ptr<const Contours> Face::outline(std::uint32_t glyph) const {
    std::lock_guard g(library().lock);
    auto &r = m->ready[glyph];
    if (r) return r;
    auto c = std::make_shared<Contours>();
    if (!FT_Load_Glyph(m->ft, glyph, FT_LOAD_NO_SCALE | FT_LOAD_NO_HINTING | FT_LOAD_NO_BITMAP) && m->ft->glyph->format == FT_GLYPH_FORMAT_OUTLINE) {
        FT_Outline &o = m->ft->glyph->outline;
        // Мельче единицы шрифта: утолщение считается без ступенек
        for (int i = 0; i < o.n_points; ++i) { o.points[i].x *= 16; o.points[i].y *= 16; }
        if (m_file.boldened) { const FT_Pos by = FT_Pos(std::lround(m->upm * 16 / 50.)); FT_Outline_EmboldenXY(&o, by, by); }         // вверх и вправо: низ букв остаётся на линии
        if (m_file.slanted) for (int i = 0; i < o.n_points; ++i) o.points[i].x += FT_Pos(std::lround(o.points[i].y * .34202));
        Taker t{c.get(), {}};
        FT_Outline_Funcs f{};
        f.move_to = [](const FT_Vector *a, void *x) { auto *q = static_cast<Taker *>(x); q->to->kinds.push_back(Contours::Move); q->to->points.push_back(at(a)); return 0; };
        f.line_to = [](const FT_Vector *a, void *x) { auto *q = static_cast<Taker *>(x); q->to->kinds.push_back(Contours::Line); q->to->points.push_back(at(a)); return 0; };
        f.conic_to = [](const FT_Vector *a, const FT_Vector *b, void *x) { auto *q = static_cast<Taker *>(x); q->to->kinds.push_back(Contours::Quad); q->to->points.insert(q->to->points.end(), {at(a), at(b)}); return 0; };
        f.cubic_to = [](const FT_Vector *a, const FT_Vector *b, const FT_Vector *d, void *x) { auto *q = static_cast<Taker *>(x); q->to->kinds.push_back(Contours::Cubic); q->to->points.insert(q->to->points.end(), {at(a), at(b), at(d)}); return 0; };
        FT_Outline_Decompose(&o, &f, &t);
        for (Point &p : c->points) { p.x /= m->upm * 16.; p.y /= m->upm * 16.; }
    }
    return r = c;
}

// ---------------------------------------------------------------- шрифты компьютера

std::shared_ptr<const Face> Fonts::opened(const FontFile &f) {
    const auto i = m_faces.find(f);
    return i != m_faces.end() ? i->second : m_faces[f] = Face::open(f, mine(f.path));
}
void Fonts::refresh(const std::string &folder) {
    std::lock_guard g(m_lock);
    m_folder = folder;
    m_faces.clear();                               // начертания, что ещё рисуют, живут у того, кто рисует
    m_found.clear();
    m_other.clear();
    reload(folder);
    ++m_version;
}
std::shared_ptr<const Face> Fonts::face(const FontWish &w) {
    std::lock_guard g(m_lock);
    if (const auto i = m_found.find(w); i != m_found.end()) return i->second;
    auto f = find(w);
    auto r = f ? opened(*f) : nullptr;
    if (!r && w.family != "Arial" && (f = find({"Arial", w.bold, w.italic}))) r = opened(*f);
    return m_found[w] = r;
}
std::shared_ptr<const Face> Fonts::other(std::u32string_view s, const FontWish &w) {
    std::lock_guard g(m_lock);
    if (m_other.size() > 2000) m_other.clear();
    const auto [i, fresh] = m_other.try_emplace({std::u32string(s), w});
    if (fresh) if (const auto f = fallback(s, w)) i->second = opened(*f);
    return i->second;
}
std::shared_ptr<const Face> Fonts::emoji() {
    std::lock_guard g(m_lock);
    const auto [i, fresh] = m_found.try_emplace(FontWish{"Segoe UI Emoji"});
    if (fresh) if (const auto f = find(i->first)) i->second = opened(*f);
    return i->second;
}
bool Fonts::known(const std::string &family) { std::lock_guard g(m_lock); return bool(find({family})); }

}  // namespace letters
