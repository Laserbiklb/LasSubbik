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
cbuffer Join : register(b0) { int2 frame; int kind; float k; };
float4 strip(int x, int y) { return x < 0 ? New.Load(int3(x + frame.x, y, 0)) : Old.Load(int3(min(x, frame.x - 1), y, 0)); }
float4 joined(float4 pos : SV_Position) : SV_Target {
    const int2 p = int2(pos.xy);
    if (kind == 0) return lerp(Old.Load(int3(p, 0)), New.Load(int3(p, 0)), k);
    if (kind == 1) {
        float4 c = k < .5 ? Old.Load(int3(p, 0)) : New.Load(int3(p, 0));
        return float4(c.rgb * abs(1 - 2 * k), c.a);
    }
    const float go = k * k * (3 - 2 * k);
    if (kind == 2) {                                    // новое выталкивает старое вправо
        float at = p.x - go * frame.x, base = floor(at);
        return lerp(strip(int(base), p.y), strip(int(base) + 1, p.y), at - base);
    }
    // Шторка идёт вправо, верх впереди: наклон — как на значке в меню
    const float lean = 8 / 18. * frame.y, edge = go * (frame.x + lean) - lean * pos.y / frame.y;
    return lerp(Old.Load(int3(p, 0)), New.Load(int3(p, 0)), saturate(edge - pos.x + .5));
}
