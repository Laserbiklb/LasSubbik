// Надпись на кадре. Контуры букв приходят отрезками; считается точная закраска точки и точное расстояние до края.
struct Piece { float2 a, b; float4 box; };           // отрезок и рамка своей буквы: правее неё он ничего не меняет
StructuredBuffer<Piece> Pieces : register(t0);
cbuffer Look : register(b0) {
    float4 toX, toY;           // место в надписи → точка картинки
    float4 inX, inY;           // и обратно
    float4 area;               // левый верх картинки в точках кадра; ширина и высота
    float reach, less, uneven, part;   // до какого расстояния считать; во сколько раз мельче картинка расстояний; буквы растянуты; доля
    float2 shift, softAt;      // сдвиг тени; левый верх мягкой картинки
    float2 softSize, softDots; // её размер в надписи и в точках
    int mode, kind, dots, reversed_;
    float4 shape;              // рамка градиента или прямоугольник плашки
    float2 round_, turn;       // скругление; направление градиента
    float power, plus_, half_, scale;
    float2 lean; float2 choke;      // наименьшее и наибольшее растяжение; крутизна спада внутри букв
    float4 color[10];          // умножены на прозрачность
    float4 at[3];
    // Эффекты на самих буквах: свечение, тень внутрь, выпуклость
    float4 innerAt[3], innerDots[2];                 // место мягких картинок в надписи и их размер в точках
    float4 glowed, shaded, lighted, darkened;        // цвет и сила
    float4 sun;                                      // куда светит; высота света; крутизна
    int glowOn, shadeOn, bevelOn, across;            // shadeOn 2 — тень без размытия, в точках картинки
};
struct Out { float4 pos : SV_Position; nointerpolation float2 a : A, b : B; float2 p : P; };
float2 place(float2 p) { return float2(dot(toX.xyz, float3(p, 1)), dot(toY.xyz, float3(p, 1))) - area.xy; }
float4 screen(float2 p) { return float4(p / area.zw * float2(2, -2) + float2(-1, 1), 0, 1); }

// ---------- Закраска: сколько площади точки правее отрезка. Сумма по контуру — сколько раз точка обойдена
Out cover(uint v : SV_VertexID, uint i : SV_InstanceID) {
    Piece s = Pieces[i];
    Out o;
    o.a = place(s.a); o.b = place(s.b);
    float2 c0 = place(s.box.xy), c1 = place(s.box.zy), c2 = place(s.box.xw), c3 = place(s.box.zw);
    float right = ceil(max(max(c0.x, c1.x), max(c2.x, c3.x))) + 1;
    float2 lo = floor(min(o.a, o.b)), hi = float2(right, ceil(max(o.a.y, o.b.y)));
    o.p = float2(v & 1 ? hi.x : lo.x, v & 2 ? hi.y : lo.y);
    o.pos = screen(o.p);
    return o;
}
float under(float u) { return u <= 0 ? 0 : u >= 1 ? u - .5 : .5 * u * u; }
float covered(Out i) : SV_Target {
    float2 p = floor(i.pos.xy);
    float ya = clamp(i.a.y, p.y, p.y + 1), yb = clamp(i.b.y, p.y, p.y + 1), dy = yb - ya;
    if (dy == 0) return 0;
    float k = (i.b.x - i.a.x) / (i.b.y - i.a.y);
    float u0 = p.x + 1 - (i.a.x + (ya - i.a.y) * k), u1 = p.x + 1 - (i.a.x + (yb - i.a.y) * k);
    if (min(u0, u1) >= 1) return dy;
    if (max(u0, u1) <= 0) return 0;
    return dy * (abs(u1 - u0) < 1e-3 ? saturate((u0 + u1) / 2) : (under(u1) - under(u0)) / (u1 - u0));
}

// ---------- Расстояние до ближайшего отрезка: остаётся наименьшее
Out near_(uint v : SV_VertexID, uint i : SV_InstanceID) {
    Piece s = Pieces[i];
    Out o;
    o.a = s.a; o.b = s.b;
    float2 e = s.b - s.a;
    float n = length(e);
    e = n > 1e-6 ? e / n : float2(1, 0);
    o.p = (v & 1 ? s.b + e * reach : s.a - e * reach) + float2(-e.y, e.x) * (v & 2 ? reach : -reach);
    o.pos = screen(place(o.p));
    return o;
}
float nearest(Out i) : SV_Target {
    float2 e = i.b - i.a, q = i.p - i.a;
    return length(q - e * saturate(dot(q, e) / max(dot(e, e), 1e-12)));
}

// ---------- Краски
Texture2D<float> Cover : register(t0);
Texture2D<float> Near : register(t1);
Texture2D<float> Soft : register(t2);
Texture2D<float4> Layer : register(t3);
Texture2D<float> Letters : register(t4);             // сами буквы: под полупрозрачными ничего не видно
Texture2D<float> Glow : register(t5);
Texture2D<float> Shade : register(t6);
Texture2D<float> Height : register(t7);

struct Full { float4 pos : SV_Position; };
Full whole(uint v : SV_VertexID) { Full o; o.pos = float4(v & 1 ? 1 : -1, v & 2 ? -1 : 1, 0, 1); return o; }

float smooth_(Texture2D<float> t, float2 p, float2 size, float outside) {      // между точками; за краем — outside, меньше нуля — крайняя
    p -= .5;
    float2 b = floor(p), f = p - b;
    float r = 0;
    [unroll] for (int i = 0; i < 4; ++i) {
        int2 q = int2(b) + int2(i & 1, i >> 1);
        float v = outside >= 0 && (any(q < 0) || any(q >= int2(size))) ? outside : t.Load(int3(clamp(q, 0, int2(size) - 1), 0));
        r += v * (i & 1 ? f.x : 1 - f.x) * (i >> 1 ? f.y : 1 - f.y);
    }
    return r;
}
float covering(float2 p) { return saturate(abs(smooth_(Cover, p, area.zw, 0))); }
float far(float2 p) { return less == 1 && all(frac(p) == .5) ? Near.Load(int3(clamp(int2(floor(p)), 0, int2(area.zw) - 1), 0)) : smooth_(Near, p / less, ceil(area.zw / less), -1); }
float with(float2 p, float width) {                 // буква вместе с обводкой
    float c = covering(p);
    if (width <= 0) return c;
    float d = far(p), g = 1;
    if (uneven > 0) g = clamp(length(float2(far(p + float2(.5, 0)) - far(p - float2(.5, 0)), far(p + float2(0, .5)) - far(p - float2(0, .5)))), 1 / lean.y, 1 / lean.x);
    return max(c, saturate((width - d) / g + .5));
}
float4 paintAt(float2 q) {                           // сплошной цвет или градиент; q — место в надписи
    if (dots < 2) return color[0];
    float2 v = q - (shape.xy + shape.zw) / 2;
    float u = dot(v, turn) / (half_ * scale), w = dot(v, float2(-turn.y, turn.x)) / (half_ * scale), t;
    if (kind == 0) t = (u + 1) / 2;
    else if (kind == 1) t = length(v) / (max(shape.z - shape.x, shape.w - shape.y) / 2 * scale);
    else if (kind == 2) t = abs(u);
    else if (kind == 3) t = abs(u) + abs(w);
    else t = frac(atan2(w, u) / 6.28318530718 + 1);
    t = saturate(t);
    if (reversed_) t = 1 - t;
    float4 r = color[0];
    [unroll] for (int i = 1; i < 10; ++i) if (i < dots) {
        float a = at[(i - 1) >> 2][(i - 1) & 3], b = at[i >> 2][i & 3];
        if (t >= a) r = b > a ? lerp(color[i - 1], color[i], saturate((t - a) / (b - a))) : color[i];
    }
    return r;
}
// Краска поверх букв: осветление или умножение, где под ней что-то есть; где буквы прозрачные — цвет как есть
void lay(inout float3 base, inout float have, float4 c, float k, bool lighter) {
    k = saturate(k) * c.a;
    float3 mode_ = lighter ? base + c.rgb - base * c.rgb : base * c.rgb, top = lerp(c.rgb, mode_, have);
    float all_ = k + have * (1 - k);
    if (all_ > 0) base = (top * k + base * have * (1 - k)) / all_;
    have = all_;
}
float melted_(Texture2D<float> t, int i, float2 q) { float2 n = i == 0 ? innerDots[0].xy : i == 1 ? innerDots[0].zw : innerDots[1].xy; return smooth_(t, (q - innerAt[i].xy) / innerAt[i].zw * n, n, 0); }
float4 dressed(float4 c, float2 q, float2 p, float seen = 1) {      // seen — какая доля точки внутри контура: у картинки край свой
    float have = c.a;
    float3 base = have > 0 ? c.rgb / have : 0;
    [branch] if (glowOn) { float m = melted_(Glow, 0, q); lay(base, have, glowed, saturate((glowOn == 2 ? 2 * m - 1 : 1 - m) * choke.x) * seen, true); }
    [branch] if (shadeOn) lay(base, have, shaded, saturate((1 - (shadeOn == 2 ? saturate(abs(Shade.Load(int3(p, 0)))) : melted_(Shade, 1, q))) * choke.y) * seen, false);
    [branch] if (bevelOn) {
        float2 one = innerAt[2].zw / innerDots[1].xy;    // точка картинки высот в надписи
        float gx = (melted_(Height, 2, q + float2(one.x, 0)) - melted_(Height, 2, q - float2(one.x, 0))) / (2 * one.x) * sun.w;
        float gy = (melted_(Height, 2, q + float2(0, one.y)) - melted_(Height, 2, q - float2(0, one.y))) / (2 * one.y) * sun.w;
        float d = (sun.z - gx * sun.x - gy * sun.y) / sqrt(gx * gx + gy * gy + 1) - sun.z;       // светлее или темнее ровного места
        lay(base, have, darkened, -d / sun.z * seen, false);
        lay(base, have, lighted, d / (1 - sun.z) * seen, true);
    }
    return float4(base * have, have);
}
float4 paint(Full i) : SV_Target {
    float2 p = i.pos.xy, d = p + area.xy;
    float2 q = float2(dot(inX.xyz, float3(d, 1)), dot(inY.xyz, float3(d, 1)));
    [branch] if (mode == 0) return dressed(paintAt(q), q, p) * covering(p);        // буквы
    [branch] if (mode == 5) {                        // сама картинка с эффектами: прозрачность — её собственная
        float4 c = Layer.Load(int3(d, 0));
        return c.a > 0 ? float4(dressed(float4(c.rgb / c.a, 1), q, p, covering(p)).rgb, 1) * c.a : 0;
    }
    [branch] if (mode == 6) {                        // обводка внутри букв
        float d_ = far(p), g = 1;
        if (uneven > 0) g = clamp(length(float2(far(p + float2(.5, 0)) - far(p - float2(.5, 0)), far(p + float2(0, .5)) - far(p - float2(0, .5)))), 1 / lean.y, 1 / lean.x);
        return paintAt(q) * covering(p) * saturate((power - d_) / g + .5);
    }
    [branch] if (mode == 1) return paintAt(q) * (plus_ > 0 ? max(0, with(p, power) - with(p, plus_)) : with(p, power)) * (part > 0 ? 1 - saturate(abs(Letters.Load(int3(p, 0)))) : 1);     // обводка и бока
    [branch] if (mode == 2) return color[0] * with(p - shift, power);              // чёткая тень
    [branch] if (mode == 3) return color[0] * smooth_(Soft, (q - softAt) / softSize * softDots, softDots, 0);        // сияние и мягкая тень
    // Плашка: у скругления свои радиусы по сторонам
    float2 c = (shape.xy + shape.zw) / 2, h = (shape.zw - shape.xy) / 2, e = abs(q - c) - (h - round_);
    float2 gx = float2(inX.x, inY.x), gy = float2(inX.y, inY.y), s = sign(q - c);
    float dist, len;
    if (min(round_.x, round_.y) > 0 && all(e > 0)) {
        float2 n = e / round_;
        float k = length(n);
        float2 g = n / max(k, 1e-6) / round_ * s;
        dist = k - 1;
        len = length(float2(dot(g, gx), dot(g, gy)));
        return color[0] * saturate(.5 - dist / max(len, 1e-9));
    }
    float2 o = abs(q - c) - h;
    return color[0] * saturate(.5 - o.x / length(float2(inX.x, inX.y))) * saturate(.5 - o.y / length(float2(inY.x, inY.y)));
}

// ---------- Мягкая картинка: силуэт с обводкой, потом три размытия
float silhouette(Full i) : SV_Target {
    float c = saturate(abs(Cover.Load(int3(i.pos.xy, 0))));
    return power > 0 ? max(c, saturate(power + .5 - Near.Load(int3(i.pos.xy, 0)) * scale)) : c;
}
float blurred(Full i) : SV_Target {                  // простое окно 2r + 1, за краем пусто
    int r = kind;
    float s = 0;
    for (int y = -r; y <= r; ++y) for (int x = -r; x <= r; ++x) s += Soft.Load(int3(i.pos.xy + float2(x, y), 0));
    return min(s / ((2 * r + 1) * (2 * r + 1)) * power, 1) * plus_;
}
// Высота букв для выпуклости: растёт от края внутрь
float risen(Full i) : SV_Target { return abs(Cover.Load(int3(i.pos.xy, 0))) >= .5 ? saturate(Near.Load(int3(i.pos.xy, 0)) * scale) : 0; }
float melted(Full i) : SV_Target {                   // Гаусс, один проход; за краем пусто
    float s = 0, all_ = 0;
    for (int k = -kind; k <= kind; ++k) {
        float w = exp(-.5 * k * k / (power * power));
        s += w * Soft.Load(int3(int2(i.pos.xy) + int2(shift) * k, 0));
        all_ += w;
    }
    return s / all_;
}
// Потёртость: три слоя плавного шума, узор лежит на надписи
float knot(int2 c, int seed) {
    uint h = uint(c.x) * 374761393u + uint(c.y) * 668265263u + uint(seed) * 2147483647u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return ((h ^ (h >> 16)) & 0xFFFF) / 65535.;
}
float noise(float2 p, float cell, int seed) {
    p /= cell;
    float2 b = floor(p), f = p - b;
    f = f * f * (3 - 2 * f);
    int2 c = int2(b);
    return lerp(lerp(knot(c, seed), knot(c + int2(1, 0), seed), f.x), lerp(knot(c + int2(0, 1), seed), knot(c + int2(1, 1), seed), f.x), f.y);
}
float4 worn(Full i) : SV_Target {
    float2 d = i.pos.xy + area.xy, q = float2(dot(inX.xyz, float3(d, 1)), dot(inY.xyz, float3(d, 1))) * scale - shape.xy - .5;
    float n = noise(q, max(2, half_ * .55), kind) * .5 + noise(q, max(1.5, half_ * .16), kind + 7) * .3 + noise(q, max(1, half_ * .045), kind + 13) * .2;
    return float4(0, 0, 0, saturate((n - power) / .12));
}

// ---------- Готовая ровная надпись на листе: сетка и перспектива
struct Node { float2 uv, q; float4 pos; };
StructuredBuffer<Node> Nodes : register(t0);
SamplerState Fine : register(s0);
struct Sheet { float4 pos : SV_Position; float2 uv : U; float2 q : Q; };
Sheet laid(uint v : SV_VertexID) {
    static const uint2 k[6] = {uint2(0, 0), uint2(1, 0), uint2(0, 1), uint2(0, 1), uint2(1, 0), uint2(1, 1)};
    uint cell = v / 6, n = uint(across);
    uint2 c = uint2(cell % n, cell / n) + k[v % 6];
    Node a = Nodes[c.y * (n + 1) + c.x];
    Sheet o;
    o.pos = a.pos; o.uv = a.uv; o.q = a.q;
    return o;
}
float4 sheet(Sheet i) : SV_Target {
    float4 c = Layer.Sample(Fine, i.uv);
    [branch] if (mode) {                             // шторка: сеткой не гнётся
        float2 o = abs(i.q - (shape.xy + shape.zw) / 2) - (shape.zw - shape.xy) / 2, gx = ddx(i.q), gy = ddy(i.q);
        c *= saturate(.5 - o.x / length(float2(gx.x, gy.x))) * saturate(.5 - o.y / length(float2(gx.y, gy.y)));
    }
    return c;
}

// ---------- Наложение на видео
Texture2D<float4> Back : register(t2);
float4 blended(Full i) : SV_Target {
    float4 s = Layer.Load(int3(i.pos.xy - area.xy, 0)) * power, b = Back.Load(int3(i.pos.xy - shift, 0));
    float3 cs = s.a > 0 ? saturate(s.rgb / s.a) : 0, cb = b.a > 0 ? saturate(b.rgb / b.a) : 0, r;
    if (kind == 1) r = cb * cs;
    else if (kind == 2) r = cb <= .5 ? 2 * cb * cs : 1 - 2 * (1 - cb) * (1 - cs);
    else if (kind == 3) {
        float3 d = cb <= .25 ? ((16 * cb - 12) * cb + 4) * cb : sqrt(cb);
        r = cs <= .5 ? cb - (1 - 2 * cs) * cb * (1 - cb) : cb + (2 * cs - 1) * (d - cb);
    } else r = cb + cs - cb * cs;
    return float4(s.rgb * (1 - b.a) + b.rgb * (1 - s.a) + s.a * b.a * r, s.a + b.a - s.a * b.a);
}
// Размытие всей надписи: мельче в kind раз, два прохода, обратно
float4 smaller(Full i) : SV_Target {
    int2 q = int2(i.pos.xy) * kind;
    float4 s = 0;
    for (int y = 0; y < kind; ++y) for (int x = 0; x < kind; ++x) s += Layer.Load(int3(q + int2(x, y), 0));      // за краем пусто
    return s / (kind * kind);
}
float4 hazed(Full i) : SV_Target {
    float4 s = 0;
    float all = 0;
    for (int k = -kind; k <= kind; ++k) {
        float w = exp(-.5 * k * k / (power * power));
        s += w * Layer.Load(int3(int2(i.pos.xy) + int2(shift) * k, 0));
        all += w;
    }
    return s / all;
}
float4 larger(Full i) : SV_Target {
    float2 p = i.pos.xy / kind - .5, b = floor(p), f = p - b;
    int2 q = int2(b);
    return lerp(lerp(Layer.Load(int3(q, 0)), Layer.Load(int3(q + int2(1, 0), 0)), f.x), lerp(Layer.Load(int3(q + int2(0, 1), 0)), Layer.Load(int3(q + int2(1, 1), 0)), f.x), f.y);
}
float4 stamp(Full i) : SV_Target { return Layer.Load(int3(i.pos.xy - area.xy, 0)) * power; }
