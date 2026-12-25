// Шрифты Windows: имя → файл, замена для недостающих букв. DirectWrite.
#include "face.h"
#include <windows.h>
#include <dwrite_3.h>
#include <wrl/client.h>
#include <algorithm>
#include <cmath>

namespace letters {
namespace {
using Microsoft::WRL::ComPtr;
std::wstring wide(std::string_view s) { std::wstring w(std::size_t(MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0)), 0); MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), int(w.size())); return w; }
std::string narrow(const std::wstring &w) { std::string s(std::size_t(WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), nullptr, 0, nullptr, nullptr)), 0); WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), s.data(), int(s.size()), nullptr, nullptr); return s; }

std::optional<FontFile> fileOf(IDWriteFontFace *face, const FontWish &w, DWRITE_FONT_WEIGHT weight, DWRITE_FONT_STYLE style) {
    UINT32 n = 1;
    ComPtr<IDWriteFontFile> file;
    if (UINT32 count = 0; FAILED(face->GetFiles(&count, nullptr)) || count != 1 || FAILED(face->GetFiles(&n, &file))) return {};
    const void *key = nullptr;
    UINT32 size = 0, length = 0;
    ComPtr<IDWriteFontFileLoader> loader;
    ComPtr<IDWriteLocalFontFileLoader> local;
    if (FAILED(file->GetReferenceKey(&key, &size)) || FAILED(file->GetLoader(&loader)) || FAILED(loader.As(&local)) || FAILED(local->GetFilePathLengthFromKey(key, size, &length))) return {};
    std::wstring path(length + 1, 0);
    if (FAILED(local->GetFilePathFromKey(key, size, path.data(), length + 1))) return {};
    path.resize(length);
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
        m_factory->GetSystemFontSet(&m_set);
        m_factory->GetSystemFontCollection(&m_all, FALSE);
        m_factory->GetSystemFontFallback(&m_other);
    }

protected:
    std::optional<FontFile> find(const FontWish &w) override {
        if (!m_set) return {};
        const std::wstring name = wide(w.family);
        // Сначала — имена, как их видят обычные программы, потом — имена семейств
        for (const DWRITE_FONT_PROPERTY_ID by : {DWRITE_FONT_PROPERTY_ID_WIN32_FAMILY_NAME, DWRITE_FONT_PROPERTY_ID_WEIGHT_STRETCH_STYLE_FAMILY_NAME, DWRITE_FONT_PROPERTY_ID_TYPOGRAPHIC_FAMILY_NAME}) {
            const DWRITE_FONT_PROPERTY p{by, name.c_str(), nullptr};
            ComPtr<IDWriteFontSet> got;
            if (FAILED(m_set->GetMatchingFonts(&p, 1, &got)) || !got->GetFontCount()) continue;
            ComPtr<IDWriteFontFace3> best;
            int least = INT_MAX;
            for (UINT32 i = 0; i < got->GetFontCount(); ++i) {
                ComPtr<IDWriteFontFaceReference> ref;
                ComPtr<IDWriteFontFace3> face;
                if (FAILED(got->GetFontFaceReference(i, &ref)) || ref->GetSimulations() != DWRITE_FONT_SIMULATIONS_NONE || FAILED(ref->CreateFontFace(&face))) continue;
                const int off = std::abs(int(face->GetWeight()) - (w.bold ? 700 : 400)) + (w.italic != (face->GetStyle() != DWRITE_FONT_STYLE_NORMAL) ? 1000 : 0) + std::abs(int(face->GetStretch()) - 5) * 2000;
                if (off < least) { least = off; best = face; }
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
    ComPtr<IDWriteFontSet> m_set;
    ComPtr<IDWriteFontCollection> m_all;
    ComPtr<IDWriteFontFallback> m_other;
};
}  // namespace

std::shared_ptr<Fonts> systemFonts() { static const std::shared_ptr<Fonts> all = std::make_shared<WindowsFonts>(); return all; }

}  // namespace letters
