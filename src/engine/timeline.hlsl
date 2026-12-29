// Таймлайн: все клипы — одной пачкой прямоугольников со скруглением.
struct Quad {
    float4 rect;               // x, y, ширина, высота в точках экрана
    float4 a, b;               // цвет и второй цвет косых полос
    float4 edge;               // цвет полоски слева
    float radius, stripe, left, pad;   // скругление, ширина косой полосы (0 — нет), ширина полоски слева
};
StructuredBuffer<Quad> quads : register(t0);
cbuffer View : register(b0) { float2 size; float2 unused; };

struct Out {
    float4 at : SV_Position;
    nointerpolation uint i : I;
};
Out bars(uint v : SV_VertexID, uint i : SV_InstanceID) {
    const Quad q = quads[i];
    const float2 p = q.rect.xy + q.rect.zw * float2(v & 1, v >> 1);
    Out o;
    o.at = float4(p / size * float2(2, -2) + float2(-1, 1), 0, 1);
    o.i = i;
    return o;
}

float4 bar(Out o) : SV_Target {
    const Quad q = quads[o.i];
    const float2 p = o.at.xy - q.rect.xy, half_ = q.rect.zw / 2;
    float4 c = q.a;
    if (q.stripe > 0) {
        const float t = frac((p.x + p.y) * .70710678 / (2 * q.stripe)) * 2 * q.stripe;
        c = lerp(c, q.b, saturate(t - q.stripe + .5) * saturate(2 * q.stripe - t + .5));
    }
    if (p.x < q.left) c = float4(q.edge.rgb, c.a);
    if (q.radius > 0) {
        const float2 d = abs(p - half_) - half_ + q.radius;
        c.a *= saturate(q.radius + .5 - length(max(d, 0)) - min(max(d.x, d.y), 0));
    }
    return c;
}

// ---------- Миниатюры: куски общей картинки, скруглённые вместе со своим клипом
struct Tile {
    float4 rect;               // место миниатюры на экране
    float4 bar;                // место всего клипа
    float4 uv;                 // место в общей картинке, доли: левый верх и размер
    float radius, alpha, slice, level;
};
StructuredBuffer<Tile> tilesIn : register(t0);
Texture2DArray<float4> atlas : register(t1);
SamplerState smooth_ : register(s0);

float inside(float2 at, float4 bar, float radius) {
    const float2 p = at - bar.xy, h = bar.zw / 2, d = abs(p - h) - h + radius;
    return saturate(radius + .5 - length(max(d, 0)) - min(max(d.x, d.y), 0));
}
Out tiles(uint v : SV_VertexID, uint i : SV_InstanceID) {
    const Tile q = tilesIn[i];
    Out o;
    o.at = float4((q.rect.xy + q.rect.zw * float2(v & 1, v >> 1)) / size * float2(2, -2) + float2(-1, 1), 0, 1);
    o.i = i;
    return o;
}
float4 tile(Out o) : SV_Target {
    const Tile q = tilesIn[o.i];
    float w, h, n;
    atlas.GetDimensions(w, h, n);
    const float2 half_ = exp2(max(0, ceil(q.level))) * .5 / float2(w, h);       // соседние миниатюры не подмешиваются
    const float2 uv = clamp(q.uv.xy + (o.at.xy - q.rect.xy) / q.rect.zw * q.uv.zw, q.uv.xy + half_, q.uv.xy + q.uv.zw - half_);
    return float4(atlas.SampleLevel(smooth_, float3(uv, q.slice), q.level).rgb, q.alpha * inside(o.at.xy, q.bar, q.radius));
}

// ---------- Волна: на каждую точку экрана — самое низкое и самое высокое место её отрезка
cbuffer Sound : register(b1) {
    float4 place;              // что рисуем на экране
    float4 whole;              // весь клип: по нему скругление и высота
    float4 ink;
    int start;                 // отсчёт у левого края place
    float part, step_;         // доля отсчёта; отсчётов на точку, меньше нуля — звук назад
    int first, offset, count;  // длина отрезка уровня, где он в списке, сколько их
    float radius_;
    int single;                // крупно: отсчёты соединены линией
    float gain;                // громкость клипа здесь: тише звук — ниже волна
    float3 spare_;
};
Buffer<float2> peaks : register(t2);

Out wave(uint v : SV_VertexID) {
    Out o;
    o.at = float4((place.xy + place.zw * float2(v & 1, v >> 1)) / size * float2(2, -2) + float2(-1, 1), 0, 1);
    o.i = 0;
    return o;
}
float2 sampleAt(int i) { return i < 0 || i >= count ? 0 : clamp(peaks[offset + i] * gain, -1, 1); }
float4 waved(Out o) : SV_Target {
    const float x = o.at.x - .5 - place.x, a = part + x * step_, b = a + step_, mid = whole.y + whole.w / 2, high = whole.w / 2 - 1;
    float2 p;
    float dot_ = 0;
    if (single) {
        const float la = floor(a), lb = floor(b);
        const float2 va = lerp(sampleAt(start + int(la)), sampleAt(start + int(la) + 1), a - la), vb = lerp(sampleAt(start + int(lb)), sampleAt(start + int(lb) + 1), b - lb);
        p = float2(min(va.x, vb.x), max(va.y, vb.y));
        const float wide_ = 1 / abs(step_);
        if (wide_ > 6) {       // видны сами отсчёты: точками
            const float c = round((a + b) / 2), dx = (c - (a + b) / 2) * wide_;
            const float2 v = sampleAt(start + int(c));
            const float2 dy = o.at.y - (mid - v * high);
            const float r = min(3, wide_ / 4);
            dot_ = start + int(c) >= 0 && start + int(c) < count ? saturate(r + .5 - min(length(float2(dx, dy.x)), length(float2(dx, dy.y)))) : 0;
        }
    } else {
        const int from = start + int(floor(min(a, b))), to = start + int(floor(max(a, b) - 1e-4));
        const int lo = int(uint(max(from, 0)) / uint(first)), hi = min(int(uint(max(to, 0)) / uint(first)) + 1, count - 1);     // и начало следующего: соседние столбики смыкаются
        p = to < 0 || lo > hi ? 0 : sampleAt(lo);
        [loop] for (int i = lo + 1; i <= hi && i < lo + 24; ++i) { const float2 q = sampleAt(i); p = float2(min(p.x, q.x), max(p.y, q.y)); }
    }
    // Не тоньше точки: тишина — линия, а не пустота; крупно сама волна — линия
    const float centre = mid - (p.x + p.y) / 2 * high, thick = max((p.y - p.x) / 2 * high, single ? .75 : .5);
    const float top = centre - thick, bottom = centre + thick;
    const float cover = max(dot_, saturate(o.at.y - top + .5) * saturate(bottom - o.at.y + .5));
    return float4(ink.rgb, ink.a * cover * inside(o.at.xy, whole, radius_));
}
