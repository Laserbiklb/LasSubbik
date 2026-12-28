#include "smallpic.h"
#include "files.h"
#include "psd.h"
#include "report.h"
#include <memory>
#include <propidl.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <windows.h>

using Microsoft::WRL::ComPtr;

// Windows не читает файлы Photoshop: берём готовую картинку, что лежит в самом файле
static QImage readPsd(const core::fs::path &file, int side) {
    core::Psd psd;
    std::vector<std::uint8_t> dots;
    if (psd.open(file) != core::Psd::Fail::None || !psd.merged(dots) || dots.size() < std::size_t(psd.width()) * std::size_t(psd.height()) * 4) return {};
    const QImage i = QImage(dots.data(), psd.width(), psd.height(), psd.width() * 4, QImage::Format_RGBA8888).convertToFormat(QImage::Format_ARGB32_Premultiplied);
    return std::max(i.width(), i.height()) > side ? i.scaled(side, side, Qt::KeepAspectRatio, Qt::SmoothTransformation) : i;
}

QImage SmallPictures::read(const core::fs::path &file, int side) {
    if (const QString e = QString::fromStdWString(file.extension().wstring()).toLower(); e == QStringLiteral(".psd") || e == QStringLiteral(".psb")) return readPsd(file, side);
    const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const auto work = [&]() -> QImage {
        ComPtr<IWICImagingFactory> wic;
        ComPtr<IWICBitmapDecoder> d;
        ComPtr<IWICBitmapFrameDecode> f;
        ComPtr<IWICFormatConverter> c;
        UINT w = 0, h = 0;
        if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic))) || FAILED(wic->CreateDecoderFromFilename(file.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &d))
            || FAILED(d->GetFrame(0, &f)) || FAILED(f->GetSize(&w, &h)) || !w || !h) return {};
        // Фото с телефона лежит боком: как повернуть, сказано в самом файле
        WICBitmapTransformOptions turn = WICBitmapTransformRotate0;
        if (ComPtr<IWICMetadataQueryReader> q; SUCCEEDED(f->GetMetadataQueryReader(&q))) for (const wchar_t *name : {L"/app1/ifd/{ushort=274}", L"/ifd/{ushort=274}"}) {
            PROPVARIANT v;
            PropVariantInit(&v);
            static constexpr int kTurns[9] = {0, 0, WICBitmapTransformFlipHorizontal, WICBitmapTransformRotate180, WICBitmapTransformFlipVertical, WICBitmapTransformRotate90 | WICBitmapTransformFlipHorizontal, WICBitmapTransformRotate90,
                                              WICBitmapTransformRotate270 | WICBitmapTransformFlipHorizontal, WICBitmapTransformRotate270};
            if (SUCCEEDED(q->GetMetadataByName(name, &v)) && v.vt == VT_UI2 && v.uiVal <= 8) { turn = WICBitmapTransformOptions(kTurns[v.uiVal]); PropVariantClear(&v); break; }
            PropVariantClear(&v);
        }
        const double k = std::min(1., double(side) / std::max(w, h));
        const UINT tw = std::max(1u, UINT(std::lround(w * k))), th = std::max(1u, UINT(std::lround(h * k)));
        ComPtr<IWICBitmapScaler> small_;
        ComPtr<IWICBitmap> held;
        ComPtr<IWICBitmapFlipRotator> r;
        UINT rw = 0, rh = 0;
        if (FAILED(wic->CreateFormatConverter(&c)) || FAILED(c->Initialize(f.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom)) || FAILED(wic->CreateBitmapScaler(&small_))
            || FAILED(small_->Initialize(c.Get(), tw, th, WICBitmapInterpolationModeFant)) || FAILED(wic->CreateBitmapFromSource(small_.Get(), WICBitmapCacheOnLoad, &held)) || FAILED(wic->CreateBitmapFlipRotator(&r))
            || FAILED(r->Initialize(held.Get(), turn)) || FAILED(r->GetSize(&rw, &rh))) return {};
        QImage out(int(rw), int(rh), QImage::Format_ARGB32_Premultiplied);
        if (out.isNull() || FAILED(r->CopyPixels(nullptr, UINT(out.bytesPerLine()), UINT(out.sizeInBytes()), out.bits()))) return {};
        return out;
    };
    const QImage r = work();
    if (SUCCEEDED(com)) CoUninitialize();
    return r;
}

QString SmallPictures::key(const core::Media &m, int side) { return QString::fromStdString(m.path) + QStringLiteral("|%1").arg(side); }

bool SmallPictures::lost(const core::Media &m) const {
    const QString path = QString::fromStdString(m.path) + u'|';
    for (auto i = m_all.begin(); i != m_all.end(); ++i) if (i.key().startsWith(path) && i->ready) return i->image.isNull();
    return false;
}

QImage SmallPictures::get(const core::Media &m, int side) {
    One &o = m_all[key(m, side)];
    const std::int64_t now = core::nowMs();
    if (o.busy || (o.ready && now - o.seen < 2000)) return o.image;        // файл могли переписать: раз в две секунды проверяется
    o.busy = true;
    struct Got { std::int64_t stamp = 0, size = -1; QImage image; bool same = false; };
    auto got = std::make_shared<Got>();
    report::background(this, [got, file = core::realPath(m.path), side, stamp = o.stamp, size = o.size, ready = o.ready] {
        std::error_code ec;
        got->size = std::int64_t(core::fs::file_size(file, ec));
        if (ec) got->size = -1;
        got->stamp = ec ? 0 : std::int64_t(core::fs::last_write_time(file, ec).time_since_epoch().count());
        got->same = ready && got->stamp == stamp && got->size == size;
        if (!got->same && got->size >= 0) got->image = read(file, side);
    }, [this, got, k = key(m, side)] {
        One &x = m_all[k];
        x.busy = false;
        x.seen = core::nowMs();
        if (got->same) return;
        x.ready = true;
        x.stamp = got->stamp;
        x.size = got->size;
        x.image = got->image;
        emit changed();
    });
    return o.image;
}
