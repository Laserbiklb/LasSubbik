// Эффекты видео и переходы. Собирается вместе с программой (fxc).
static const float3 kLuma = float3(.2126, .7152, .0722);
// Некоторые видеокарты при записи в 16 бит округляют вниз, и с каждым проходом картинка темнела бы.
// Прибавка меньше половины шага: точные числа остаются точными, у остальных округление — к ближайшему
static const float kEven = 1 + 1 / 4096.;

// ---------- Размытие: простое, окном 2r + 1, края повторяются. Сумма едет вдоль строки: цена не зависит от радиуса
Texture2D<float4> From : register(t0);
RWTexture2D<float4> To : register(u0);
cbuffer Box : register(b0) { int2 extent; int down, whole; float part, share; int2 unused; };   // r = whole + part, share = 1 / (2r + 1)
float4 along(int i, int line_) {
    i = clamp(i, 0, (down ? extent.y : extent.x) - 1);
    return From.Load(down ? int3(line_, i, 0) : int3(i, line_, 0));
}
[numthreads(64, 1, 1)] void blur(uint3 id : SV_DispatchThreadID) {
    const int n = int(id.x), size = down ? extent.y : extent.x;
    if (n >= (down ? extent.x : extent.y)) return;
    float4 sum = 0;
    [loop] for (int k = -whole; k <= whole; ++k) sum += along(k, n);
    float4 left = along(-whole - 1, n);
    [loop] for (int i = 0; i < size; ++i) {
        const float4 right = along(i + whole + 1, n);
        float4 c = (sum + part * (left + right)) * share * kEven;
        c.a = max(c.a, 0);                              // цвет вне 0…1 живёт до конца стопки
        To[down ? int2(n, i) : int2(i, n)] = c;
        left = along(i - whole, n);
        sum += right - left;
    }
}

// ---------- Эффекты по точкам: подряд идущие считаются за один проход
Texture2D<float4> Picture : register(t0);
Texture2D<float4> Blurred : register(t1);
Buffer<float4> Table : register(t2);
struct Step { int4 kind; float4 a, b, c; };
cbuffer Steps : register(b0) {
    int2 size, flip;           // точек; отразить вбок, вверх дном
    float2 unit;               // точка картинки → единицы, где меньшая сторона — 1080
    float sharp;               // сила резкости, первым действием
    int count, last;           // last — в конце лишний свет срезается
    int3 unused1;
    Step steps[16];
};

uint3 mix3(uint3 v) {          // pcg3d: одинаково на всех видеокартах, только целые числа
    v = v * 1664525u + 1013904223u;
    v.x += v.y * v.z; v.y += v.z * v.x; v.z += v.x * v.y;
    v ^= v >> 16u;
    v.x += v.y * v.z; v.y += v.z * v.x; v.z += v.x * v.y;
    return v;
}
float grain(int2 p, int frame, int seed) { return float(mix3(uint3(uint2(p) ^ uint(seed), uint(frame) + uint(seed) * 7919u)).x >> 8) / 8388607.5 - 1; }

float3 color(float3 c, Step s) {
    float y = dot(c, kLuma);
    c.r *= 1 + .2 * s.a.w;                              // теплота
    c.b *= 1 - .2 * s.a.w;
    float now = dot(c, kLuma);
    if (now > 1e-5 && y > 0) c *= y / now;
    c *= s.a.x;                                         // яркость: уже 2^b
    c = (c - .5) * s.a.y + .5;                          // контраст
    y = saturate(dot(c, kLuma));
    float dark = 1 - y;
    c += .25 * (s.b.x * dark * dark * dark + s.b.y * y * y * y);
    y = dot(c, kLuma);
    return y + (c - y) * s.a.z;                         // сочность
}
float3 cube(float3 c, Step s) {
    const int line_ = s.kind.y, side = s.kind.z;
    float3 q = saturate((c - s.a.xyz) * s.b.xyz);       // b — 1 / ширина диапазона
    if (line_) {
        float3 p = q * (line_ - 1);
        int3 i = min(int3(p), line_ - 2);
        float3 f = p - i;
        q = float3(lerp(Table[i.x].x, Table[i.x + 1].x, f.x), lerp(Table[i.y].y, Table[i.y + 1].y, f.y), lerp(Table[i.z].z, Table[i.z + 1].z, f.z));
    }
    if (side) {                                         // по тетраэдрам
        float3 p = saturate(q) * (side - 1);
        int3 i = min(int3(p), side - 2);
        float3 f = p - i;
        const int3 stride = int3(1, side, side * side);
        const int at = line_ + dot(i, stride);
        float hi = max(f.x, max(f.y, f.z)), lo = min(f.x, min(f.y, f.z)), mid = f.x + f.y + f.z - hi - lo;
        const int first = f.x == hi ? stride.x : f.y == hi ? stride.y : stride.z;
        const int far_ = f.z == lo ? stride.z : f.y == lo ? stride.y : stride.x;
        // Все три равны: оба выбора — одна ось, но её вес нулевой, и ответ тот же
        const int all = stride.x + stride.y + stride.z;
        q = Table[at].rgb * (1 - hi) + Table[at + first].rgb * (hi - mid) + Table[at + all - far_].rgb * (mid - lo) + Table[at + all].rgb * lo;
    }
    return lerp(c, q, s.a.w);
}
float2 chroma(float3 c) { float y = dot(c, kLuma); return float2((c.b - y) / 1.8556, (c.r - y) / 1.5748); }

float4 effects(float4 pos : SV_Position) : SV_Target {
    const int2 p = int2(pos.xy), from = flip ? size - 1 - p : p;
    float4 src = Picture.Load(int3(from, 0));
    float a = src.a;
    float3 c = a > 0 ? src.rgb / a : 0;
    [branch] if (sharp != 0) {
        float4 b = Blurred.Load(int3(from, 0));
        c += sharp * (dot(c, kLuma) - dot(b.a > 0 ? b.rgb / b.a : c, kLuma));
    }
    [loop] for (int i = 0; i < count; ++i) {
        const Step s = steps[i];
        [branch] if (s.kind.x == 0) c = color(c, s);
        else if (s.kind.x == 1) c = cube(c, s);
        else if (s.kind.x == 4) {
            // Точки шума стоят на точках картинки: при размере в одну точку он резкий
            float2 q = p * unit * s.a.y, base = floor(q), f = q - base;
            f = f * f * (3 - 2 * f);
            int2 g = int2(base);
            float n = lerp(lerp(grain(g, s.kind.y, s.kind.z), grain(g + int2(1, 0), s.kind.y, s.kind.z), f.x),
                           lerp(grain(g + int2(0, 1), s.kind.y, s.kind.z), grain(g + 1, s.kind.y, s.kind.z), f.x), f.y);
            c += .15 * s.a.x * n * (1 - .5 * abs(2 * saturate(dot(c, kLuma)) - 1));
        } else if (s.kind.x == 5) {
            float d = length((p + .5) / size * 2 - 1);
            c *= 1 - s.a.x * smoothstep(s.a.y, s.a.z, d);
        } else {                                        // убрать цвет фона
            float y = dot(c, kLuma), d;
            float2 v = chroma(c);
            d = distance(v, s.b.xy);
            a *= smoothstep(s.a.x, s.a.y, d);
            float along_ = max(dot(v, s.b.zw), 0) * s.a.z * (1 - smoothstep(s.a.y, s.a.y + .2, d));
            v -= s.b.zw * along_;
            float r = y + 1.5748 * v.y, b = y + 1.8556 * v.x;
            c = float3(r, (y - .2126 * r - .0722 * b) / .7152, b);
        }
    }
    if (last) c = saturate(c);
    return float4(c * a, a) * kEven;
}

// ---------- Переход: две готовые картинки размером с кадр
Texture2D<float4> Old : register(t0);
Texture2D<float4> New : register(t1);
cbuffer Join : register(b0) { int2 frame; int kind; float k; int side; int3 unused2; };       // side: вправо, влево, вниз, вверх
static const float kPi = 3.14159265;
float4 at0(int2 q) { return Old.Load(int3(clamp(q, 0, frame - 1), 0)); }
float4 at1(int2 q) { return New.Load(int3(clamp(q, 0, frame - 1), 0)); }
float4 tap(bool next, float2 p) {                       // между точками, края повторяются
    const float2 q = p - .5, b = floor(q), f = q - b;
    const int2 i = int2(b);
    float4 c;
    [branch] if (next) c = lerp(lerp(at1(i), at1(i + int2(1, 0)), f.x), lerp(at1(i + int2(0, 1)), at1(i + 1), f.x), f.y);
    else c = lerp(lerp(at0(i), at0(i + int2(1, 0)), f.x), lerp(at0(i + int2(0, 1)), at0(i + 1), f.x), f.y);
    return c;
}
float4 mean(bool next, float2 p, float2 dx, float2 dy) { return (tap(next, p - dx - dy) + tap(next, p + dx - dy) + tap(next, p - dx + dy) + tap(next, p + dx + dy)) / 4; }
float inside(float2 p) { const float2 d = min(p, frame - p); return saturate(min(d.x, d.y) + .5); }
float2 toward() { return side == 0 ? float2(1, 0) : side == 1 ? float2(-1, 0) : side == 2 ? float2(0, 1) : float2(0, -1); }
// Новое встык за старым, со стороны, откуда оно въезжает
float4 strip(int2 q) {
    const int2 on = q - (q >= frame ? frame : 0) + (q < 0 ? frame : 0);
    return any(q < 0) || any(q >= frame) ? at1(on) : at0(q);
}
float4 moved(float2 at) {                               // at — место на ленте, по точкам
    const float2 b = floor(at), f = at - b;
    const float t = side < 2 ? f.x : f.y;
    return lerp(strip(int2(b)), strip(int2(b) + (side < 2 ? int2(1, 0) : int2(0, 1))), t);
}
float chance(int2 v) { uint n = uint(v.x) * 1597334677u ^ uint(v.y) * 3812015801u; n = (n ^ (n >> 15)) * 2246822519u; n ^= n >> 13; return float(n & 0xffffffu) / 16777216.; }

float4 joined(float4 pos : SV_Position) : SV_Target {
    const int2 p = int2(pos.xy);
    const float4 a = at0(p), b = at1(p);
    const float go = k * k * (3 - 2 * k), top = sin(kPi * k);
    const float2 mid = frame * .5, d = pos.xy - mid;
    if (kind == 0) return lerp(a, b, k);
    if (kind == 1 || kind == 4) {
        float4 c = k < .5 ? a : b;
        const float m = abs(1 - 2 * k);
        return kind == 1 ? float4(c.rgb * m, c.a) : float4(lerp(c.aaa, c.rgb, m), c.a);
    }
    if (kind == 2) return moved(p - go * frame * toward());                 // новое выталкивает старое
    if (kind == 3) {                                    // верх впереди: наклон — как на значке
        const float long_ = side < 2 ? frame.x : frame.y, cross_ = side < 2 ? frame.y : frame.x;
        const float along_ = side == 0 ? pos.x : side == 1 ? frame.x - pos.x : side == 2 ? pos.y : frame.y - pos.y;
        const float lean = 8 / 18. * cross_, edge = go * (long_ + lean) - lean * (side < 2 ? pos.y : pos.x) / cross_;
        return lerp(a, b, saturate(edge - along_ + .5));
    }
    if (kind == 5) return lerp(a, b, smoothstep(.25, .75, k));              // размыто заранее
    if (kind == 6) {                                    // старое наезжает на зрителя, из-за него — новое, ещё чуть меньше
        const float z = 1 + 1.6 * k * k * k + .4 * k, w = 1.12 - .12 * go;
        return lerp(tap(false, mid + d / z), tap(true, mid + d / w), smoothstep(.25, .8, k));
    }
    if (kind == 7 || kind == 8) {                       // старое уменьшается в середину; поворот — ещё и крутится
        const float z = max(1 - go, 1e-3), turn = kind == 8 ? go * kPi * .75 : 0;
        const float2 r = float2(cos(turn), sin(turn)), q = mid + float2(d.x * r.x + d.y * r.y, d.y * r.x - d.x * r.y) / z;
        const float step_ = min(.25 / z, 4);
        const float on = saturate((min(min(q.x, frame.x - q.x), min(q.y, frame.y - q.y))) * z + .5) * saturate((1 - k) * 1e4);
        return lerp(b, mean(false, q, float2(step_, 0), float2(0, step_)), on);
    }
    if (kind == 9) return lerp(a, b, saturate(go * (length(mid) + 1) - length(d) + .5) * saturate(k * 1e4));
    if (kind == 10) {                                   // стрелка идёт от двенадцати по кругу
        float turn = atan2(d.x, -d.y) / (2 * kPi);
        turn = turn < 0 ? turn + 1 : turn;
        const float r = max(length(d), 1) * 2 * kPi;
        return lerp(a, b, saturate((k * 1.002 - turn) * r + .5) * saturate(k * 1e4));
    }
    if (kind == 11) {
        const float w = frame.x / 10., x = frac(pos.x / w) * w;
        return lerp(a, b, saturate(go * (w + 1) - x));
    }
    if (kind == 12) {
        const float s = max(1, .09 * min(frame.x, frame.y) * top);
        if (s < 1.5) return lerp(a, b, smoothstep(.35, .65, k));
        const float2 q = mid + (floor(d / s) + .5) * s, o = float2(s / 4, 0);
        return lerp(mean(false, q, o, o.yx), mean(true, q, o, o.yx), smoothstep(.35, .65, k));
    }
    if (kind == 13) {                                   // полосы дёргаются вбок, цвета расходятся
        const uint high = max(1u, uint(frame.y) / 24u);
        const int when = int(k * 14);
        const int band = int(uint(pos.y) / high / (1u + uint(chance(int2(when, 91)) * 3)));
        const float r = chance(int2(band, when)), push = (r - .5) * .22 * frame.x * top * (chance(int2(band, when + 50)) < .6 ? 1 : .15), off = .012 * frame.x * top;
        const bool next = chance(int2(band, when + 100)) < smoothstep(.15, .85, k);
        const float2 q = pos.xy + float2(push, 0);
        const float4 c = tap(next, q);
        return float4(tap(next, q + float2(off, 0)).r, c.g, tap(next, q - float2(off, 0)).b, c.a);
    }
    if (kind == 14) {                                   // камеру рванули: смаз вдоль движения
        const float fast = go * go * (3 - 2 * go), smear = .3 * sin(kPi * fast);
        float4 c = 0;
        [loop] for (int i = 0; i < 24; ++i) c += moved(clamp(p - (fast + smear * ((i + .5) / 24 - .5)) * frame * toward(), -frame * 1., frame * 2. - 2));
        return c / 24;
    }
    // Листание: лист отгибается по косой черте, видна его изнанка
    const float2 way = toward(), n = normalize(-way + .35 * float2(way.y != 0 ? 1 : 0, way.x != 0 ? 1 : 0));
    const float reach = dot(abs(n), mid), fold = lerp(reach, -reach, go), t = dot(d, n) - fold;
    if (t > 0) return float4(b.rgb * (1 - .35 * exp(-t / (.03 * frame.y)) * saturate(k * 20) * saturate((1 - k) * 20)), b.a);        // под листом — его тень
    const float2 q = pos.xy - 2 * t * n;
    const float on = inside(q) * saturate(k * 1e4);
    const float4 back = tap(false, q);
    const float shade = .82 + .18 * saturate(-t / (.06 * frame.y));
    return lerp(a, float4(lerp(back.rgb, back.aaa, .55) * shade, back.a), on * back.a);
}
