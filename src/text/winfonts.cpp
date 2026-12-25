// Шрифты Windows: имя → файл, замена для недостающих букв. DirectWrite.
#include "face.h"
#include <windows.h>
#include <dwrite_3.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <map>
#include <set>

namespace letters {
namespace {
using Microsoft::WRL::ComPtr;
std::wstring wide(std::string_view s) { std::wstring w(std::size_t(MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0)), 0); MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), int(w.size())); return w; }
std::string narrow(const std::wstring &w) { std::string s(std::size_t(WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), nullptr, 0, nullptr, nullptr)), 0); WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), s.data(), int(s.size()), nullptr, nullptr); return s; }

std::wstring pathOf(IDWriteFontFile *file) {
    const void *key = nullptr;
    UINT32 size = 0, length = 0;
    ComPtr<IDWriteFontFileLoader> loader;
    ComPtr<IDWriteLocalFontFileLoader> local;
    if (FAILED(file->GetReferenceKey(&key, &size)) || FAILED(file->GetLoader(&loader)) || FAILED(loader.As(&local)) || FAILED(local->GetFilePathLengthFromKey(key, size, &length))) return {};
    std::wstring path(length + 1, 0);
    if (FAILED(local->GetFilePathFromKey(key, size, path.data(), length + 1))) return {};
    path.resize(length);
    return path;
}

std::wstring valueOf(IDWriteFontSet *set, UINT32 i, DWRITE_FONT_PROPERTY_ID id) {
    BOOL there = FALSE, english = FALSE;
    ComPtr<IDWriteLocalizedStrings> s;
    UINT32 at = 0, n = 0;
    if (FAILED(set->GetPropertyValues(i, id, &there, &s)) || !there || !s || !s->GetCount()) return {};
    if (FAILED(s->FindLocaleName(L"en-us", &at, &english)) || !english) at = 0;
    if (FAILED(s->GetStringLength(at, &n))) return {};
    std::wstring v(n + 1, 0);
    if (FAILED(s->GetString(at, v.data(), n + 1))) return {};
    v.resize(n);
    return v;
}
FaceName nameOf(IDWriteFontSet *set, UINT32 i) {
    FaceName f{narrow(valueOf(set, i, DWRITE_FONT_PROPERTY_ID_TYPOGRAPHIC_FAMILY_NAME)), narrow(valueOf(set, i, DWRITE_FONT_PROPERTY_ID_TYPOGRAPHIC_FACE_NAME))};
    if (f.family.empty()) f.family = narrow(valueOf(set, i, DWRITE_FONT_PROPERTY_ID_WIN32_FAMILY_NAME));
    f.weight = _wtoi(valueOf(set, i, DWRITE_FONT_PROPERTY_ID_WEIGHT).c_str());
    f.stretch = _wtoi(valueOf(set, i, DWRITE_FONT_PROPERTY_ID_STRETCH).c_str());
    f.slant = _wtoi(valueOf(set, i, DWRITE_FONT_PROPERTY_ID_STYLE).c_str());
    return f;
}

std::optional<FontFile> fileOf(IDWriteFontFace *face, const FontWish &w, DWRITE_FONT_WEIGHT weight, DWRITE_FONT_STYLE style) {
    UINT32 n = 1;
    ComPtr<IDWriteFontFile> file;
    if (UINT32 count = 0; FAILED(face->GetFiles(&count, nullptr)) || count != 1 || FAILED(face->GetFiles(&n, &file))) return {};
    const std::wstring path = pathOf(file.Get());
    if (path.empty()) return {};
    FontFile r;
    r.path = narrow(path);
    r.index = int(face->GetIndex());
    r.boldened = w.bold && weight < DWRITE_FONT_WEIGHT_SEMI_BOLD;
    r.slanted = w.italic && style == DWRITE_FONT_STYLE_NORMAL;
    if (ComPtr<IDWriteFontFace5> five; SUCCEEDED(face->QueryInterface(IID_PPV_ARGS(&five))) && five->HasVariations()) {
        std::vector<DWRITE_FONT_AXIS_VALUE> v(five->GetFontAxisValueCount());
        if (SUCCEEDED(five->GetFontAxisValues(v.data(), UINT32(v.size())))) for (const auto &a : v) r.axes.push_back({_byteswap_ulong(UINT32(a.axisTag)), a.value});
    }
    return r;
}

// Текст для подбора замены
struct Source : IDWriteTextAnalysisSource {
    explicit Source(std::wstring s) : text(std::move(s)) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void **p) override { if (id == __uuidof(IUnknown) || id == __uuidof(IDWriteTextAnalysisSource)) { *p = this; return S_OK; } *p = nullptr; return E_NOINTERFACE; }
    ULONG STDMETHODCALLTYPE AddRef() override { return 1; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
    HRESULT STDMETHODCALLTYPE GetTextAtPosition(UINT32 at, const WCHAR **p, UINT32 *n) override { *p = at < text.size() ? text.data() + at : nullptr; *n = at < text.size() ? UINT32(text.size() - at) : 0; return S_OK; }
    HRESULT STDMETHODCALLTYPE GetTextBeforePosition(UINT32 at, const WCHAR **p, UINT32 *n) override { *p = at ? text.data() : nullptr; *n = at; return S_OK; }
    DWRITE_READING_DIRECTION STDMETHODCALLTYPE GetParagraphReadingDirection() override { return DWRITE_READING_DIRECTION_LEFT_TO_RIGHT; }
    HRESULT STDMETHODCALLTYPE GetLocaleName(UINT32 at, UINT32 *n, const WCHAR **p) override { *n = UINT32(text.size()) - at; *p = L"ru-ru"; return S_OK; }
    HRESULT STDMETHODCALLTYPE GetNumberSubstitution(UINT32 at, UINT32 *n, IDWriteNumberSubstitution **p) override { *n = UINT32(text.size()) - at; *p = nullptr; return S_OK; }
    std::wstring text;
};

class WindowsFonts : public Fonts {
public:
    WindowsFonts() {
        if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory3), &m_factory))) return;
        m_factory->GetSystemFontFallback(&m_other);
        reload({});
    }
    std::vector<Family> families() override {
        ComPtr<IDWriteFontSet> sets[2];
        std::string folder;
        { std::lock_guard g(m_lock); sets[0] = m_ours; sets[1] = m_set; folder = m_folder; }
        struct Row { Family f; std::set<std::array<int, 3>> kinds; };
        std::map<std::wstring, Row> all;           // без учёта регистра
        for (int k = 0; k < 2; ++k) for (UINT32 i = 0; sets[k] && i < sets[k]->GetFontCount(); ++i) {
            const auto value = [&](DWRITE_FONT_PROPERTY_ID id) { return valueOf(sets[k].Get(), i, id); };
            ComPtr<IDWriteFontFaceReference> ref;
            if (FAILED(sets[k]->GetFontFaceReference(i, &ref)) || ref->GetSimulations() != DWRITE_FONT_SIMULATIONS_NONE) continue;
            std::wstring name = value(DWRITE_FONT_PROPERTY_ID_TYPOGRAPHIC_FAMILY_NAME);
            if (name.empty()) name = value(DWRITE_FONT_PROPERTY_ID_WIN32_FAMILY_NAME);
            if (name.empty() || name[0] == L'@' || name[0] == L'.') continue;
            std::wstring low = name;
            CharLowerBuffW(low.data(), DWORD(low.size()));
            Row &r = all[low];
            if (r.f.name.empty()) r.f.name = narrow(name);
            r.kinds.insert({_wtoi(value(DWRITE_FONT_PROPERTY_ID_WEIGHT).c_str()), _wtoi(value(DWRITE_FONT_PROPERTY_ID_STRETCH).c_str()), _wtoi(value(DWRITE_FONT_PROPERTY_ID_STYLE).c_str())});
            if (k) continue;
            r.f.ours = true;
            ComPtr<IDWriteFontFile> file;
            if (SUCCEEDED(ref->GetFontFile(&file))) if (const std::string path = narrow(pathOf(file.Get())); !path.empty() && std::find(r.f.files.begin(), r.f.files.end(), path) == r.f.files.end()) r.f.files.push_back(path);
        }
        std::vector<Family> out;
        for (auto &[low, r] : all) {
            std::optional<FontFile> f;
            { std::lock_guard g(m_lock); f = find({r.f.name}); }
            const auto face = f ? Face::open(*f, r.f.ours) : nullptr;
            if (!face) continue;                   // такой не нарисовать
            r.f.faces = int(r.kinds.size());
            r.f.russian = face->has(U'Ё') && face->has(U'ё');
            for (char32_t c = U'А'; c <= U'я' && r.f.russian; ++c) r.f.russian = face->has(c);
            out.push_back(std::move(r.f));
        }
        return out;
    }

    std::vector<FaceName> faces(const std::string &path) override {
        ComPtr<IDWriteFactory5> five;
        ComPtr<IDWriteFontSetBuilder1> build;
        ComPtr<IDWriteFontFile> file;
        ComPtr<IDWriteFontSet> set;
        std::vector<FaceName> r;
        if (!m_factory || FAILED(m_factory.As(&five)) || FAILED(five->CreateFontSetBuilder(&build)) || FAILED(m_factory->CreateFontFileReference(wide(path).c_str(), nullptr, &file)) || FAILED(build->AddFontFile(file.Get())) || FAILED(build->CreateFontSet(&set))) return r;
        for (UINT32 i = 0; i < set->GetFontCount(); ++i) r.push_back(nameOf(set.Get(), i));
        if (!Face::open({path}, true)) r.clear();              // имена есть, а буквы не читаются
        std::erase_if(r, [](const FaceName &f) { return f.family.empty(); });
        return r;
    }
    std::vector<Twin> twins(const FaceName &f) override {
        ComPtr<IDWriteFontSet> sets[2];
        { std::lock_guard g(m_lock); sets[0] = m_ours; sets[1] = m_set; }
        std::vector<Twin> r;
        const std::wstring family = wide(f.family);
        for (int k = 0; k < 2; ++k) for (const auto by : {DWRITE_FONT_PROPERTY_ID_TYPOGRAPHIC_FAMILY_NAME, DWRITE_FONT_PROPERTY_ID_WIN32_FAMILY_NAME}) {
            const DWRITE_FONT_PROPERTY p{by, family.c_str(), L""};
            ComPtr<IDWriteFontSet> got;
            if (!sets[k] || FAILED(sets[k]->GetMatchingFonts(&p, 1, &got))) continue;
            for (UINT32 i = 0; i < got->GetFontCount(); ++i) {
                ComPtr<IDWriteFontFaceReference> ref;
                ComPtr<IDWriteFontFile> file;
                if (!f.alike(nameOf(got.Get(), i)) || FAILED(got->GetFontFaceReference(i, &ref)) || FAILED(ref->GetFontFile(&file))) continue;
                const std::string path = narrow(pathOf(file.Get()));
                if (!path.empty() && std::none_of(r.begin(), r.end(), [&](const Twin &t) { return t.path == path; })) r.push_back({path, k == 0});
            }
        }
        return r;
    }

protected:
    // Windows отдаёт путь своими буквами: большие и маленькие — одно и то же
    bool mine(const std::string &path) const override {
        const std::wstring a = wide(path), b = std::filesystem::path(wide(m_folder)).make_preferred().wstring();
        return !b.empty() && a.size() > b.size() && CompareStringOrdinal(a.data(), int(b.size()), b.data(), int(b.size()), TRUE) == CSTR_EQUAL;
    }
    void reload(const std::string &folder) override {
        if (!m_factory) return;
        ComPtr<IDWriteFontCollection1> now;
        m_ours.Reset();
        m_set.Reset();
        m_all.Reset();
        if (SUCCEEDED(m_factory->GetSystemFontCollection(FALSE, &now, TRUE)) && now) { now.As(&m_all); now->GetFontSet(&m_set); }
        if (!m_set) m_factory->GetSystemFontSet(&m_set);
        ComPtr<IDWriteFactory5> five;
        ComPtr<IDWriteFontSetBuilder1> build;
        std::error_code ec;
        const std::filesystem::path dir(wide(folder));
        if (folder.empty() || !std::filesystem::is_directory(dir, ec) || FAILED(m_factory.As(&five)) || FAILED(five->CreateFontSetBuilder(&build))) return;
        // Два файла с одним шрифтом — главнее положенный позже
        std::vector<std::pair<std::filesystem::file_time_type, std::filesystem::path>> files;
        for (const auto &e : std::filesystem::directory_iterator(dir, ec)) {
            std::wstring x = e.path().extension().wstring();
            CharLowerBuffW(x.data(), DWORD(x.size()));
            if (x == L".ttf" || x == L".otf" || x == L".ttc" || x == L".otc") files.push_back({e.last_write_time(ec), e.path()});
        }
        std::sort(files.begin(), files.end(), [](const auto &a, const auto &b) { return a.first != b.first ? a.first > b.first : a.second < b.second; });
        for (const auto &f : files) {
            ComPtr<IDWriteFontFile> file;
            if (SUCCEEDED(m_factory->CreateFontFileReference(f.second.c_str(), nullptr, &file))) build->AddFontFile(file.Get());        // битый просто не добавится
        }
        ComPtr<IDWriteFontSet> ours;
        if (SUCCEEDED(build->CreateFontSet(&ours)) && ours->GetFontCount()) m_ours = ours;
    }
    std::optional<FontFile> find(const FontWish &w) override {
        const std::wstring name = wide(w.family);
        // Сначала — имя семейства, как в списке, потом старые имена вроде «Segoe UI Semibold». Папка программы главнее, но для каждого начертания отдельно
        for (const DWRITE_FONT_PROPERTY_ID by : {DWRITE_FONT_PROPERTY_ID_TYPOGRAPHIC_FAMILY_NAME, DWRITE_FONT_PROPERTY_ID_WEIGHT_STRETCH_STYLE_FAMILY_NAME, DWRITE_FONT_PROPERTY_ID_WIN32_FAMILY_NAME}) {
            const DWRITE_FONT_PROPERTY p{by, name.c_str(), nullptr};
            ComPtr<IDWriteFontFace3> best;
            int least = INT_MAX;
            for (IDWriteFontSet *set : {m_ours.Get(), m_set.Get()}) {
            ComPtr<IDWriteFontSet> got;
            if (!set || FAILED(set->GetMatchingFonts(&p, 1, &got))) continue;
            for (UINT32 i = 0; i < got->GetFontCount(); ++i) {
                ComPtr<IDWriteFontFaceReference> ref;
                ComPtr<IDWriteFontFace3> face;
                if (FAILED(got->GetFontFaceReference(i, &ref)) || ref->GetSimulations() != DWRITE_FONT_SIMULATIONS_NONE || FAILED(ref->CreateFontFace(&face))) continue;
                const int off = std::abs(int(face->GetWeight()) - (w.bold ? 700 : 400)) + (w.italic != (face->GetStyle() != DWRITE_FONT_STYLE_NORMAL) ? 1000 : 0) + std::abs(int(face->GetStretch()) - 5) * 2000;
                if (off < least) { least = off; best = face; }
            }
            }
            if (best) return fileOf(best.Get(), w, best->GetWeight(), best->GetStyle());
        }
        return {};
    }
    std::optional<FontFile> fallback(std::u32string_view s, const FontWish &w) override {
        if (!m_other) return {};
        std::wstring u;
        for (const char32_t c : s) if (c < 0x10000) u += wchar_t(c); else { u += wchar_t(0xD7C0 + (c >> 10)); u += wchar_t(0xDC00 + (c & 0x3FF)); }
        Source from(u);
        UINT32 length = 0;
        float scale = 1;
        ComPtr<IDWriteFont> font;
        if (FAILED(m_other->MapCharacters(&from, 0, UINT32(u.size()), m_all.Get(), wide(w.family).c_str(), w.bold ? DWRITE_FONT_WEIGHT_BOLD : DWRITE_FONT_WEIGHT_NORMAL, w.italic ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, &length, &font, &scale)) || !font) return {};
        ComPtr<IDWriteFontFace> face;
        if (FAILED(font->CreateFontFace(&face))) return {};
        const bool made = font->GetSimulations() & DWRITE_FONT_SIMULATIONS_BOLD;
        return fileOf(face.Get(), w, made ? DWRITE_FONT_WEIGHT_NORMAL : font->GetWeight(), font->GetSimulations() & DWRITE_FONT_SIMULATIONS_OBLIQUE ? DWRITE_FONT_STYLE_NORMAL : font->GetStyle());
    }

private:
    ComPtr<IDWriteFactory3> m_factory;
    ComPtr<IDWriteFontSet> m_set, m_ours;          // Windows и папка программы
    ComPtr<IDWriteFontCollection> m_all;
    ComPtr<IDWriteFontFallback> m_other;
};
}  // namespace

bool FaceName::alike(const FaceName &o) const {
    const std::wstring a = wide(family), b = wide(o.family);
    return weight == o.weight && stretch == o.stretch && slant == o.slant && CompareStringOrdinal(a.data(), int(a.size()), b.data(), int(b.size()), TRUE) == CSTR_EQUAL;
}
std::shared_ptr<Fonts> systemFonts() { static const std::shared_ptr<Fonts> all = std::make_shared<WindowsFonts>(); return all; }

}  // namespace letters
