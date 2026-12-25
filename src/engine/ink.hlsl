// Рисунки карандашом. Закраска точки — по точному расстоянию до штриха; у одного слоя остаётся наибольшая.
struct Ink { float2 a, b, c; float ra, rb; float kind; float3 unused; };   // 0 — отрезок с круглыми концами и плавной толщиной, 1 — с прямыми, 2 — кусок заливки: край ab, середина c
StructuredBuffer<Ink> Inks : register(t0);
Texture2D<float> Cover : register(t0);
Texture2D<float4> Ready : register(t0);
cbuffer Args : register(b0) { float2 origin, size; float4 color; uint first; float3 unused; };       // origin — левый верх картинки; цвет умножен на прозрачность
struct Out { float4 pos : SV_Position; nointerpolation uint i : I; };

Out line_(uint v : SV_VertexID, uint n : SV_InstanceID) {
    Ink s = Inks[first + n];
    float2 lo, hi;
    if (s.kind > 1.5) { lo = min(min(s.a, s.b), s.c) - 1; hi = max(max(s.a, s.b), s.c) + 1; }
    else { float k = s.kind > .5 ? 1.5 : 1; lo = min(s.a - s.ra * k, s.b - s.rb * k) - 1; hi = max(s.a + s.ra * k, s.b + s.rb * k) + 1; }
    float2 p = float2(v & 1 ? hi.x : lo.x, v & 2 ? hi.y : lo.y) - origin;
    Out o;
    o.pos = float4(p / size * float2(2, -2) + float2(-1, 1), 0, 1);
    o.i = first + n;
    return o;
}
// Две окружности и касательные между ними
float cone(float2 p, float2 a, float2 b, float ra, float rb) {
    float2 ba = b - a, pa = p - a;
    float l = dot(ba, ba), r = ra - rb;
    if (l <= r * r + 1e-6) return ra >= rb ? length(pa) - ra : length(p - b) - rb;
    float n = sqrt(l), x = abs(pa.x * ba.y - pa.y * ba.x) / n, y = dot(pa, ba) / n, s = r / n, c = sqrt(1 - s * s);
    float k = y * c - x * s;                             // вдоль касательной
    if (k < 0) return length(float2(x, y)) - ra;
    if (k > n * c) return length(float2(x, y - n)) - rb;
    return x * c + y * s - ra;
}
float lined(Out i) : SV_Target {
    Ink s = Inks[i.i];
    float2 p = i.pos.xy + origin;
    if (s.kind < .5) return saturate(.5 - cone(p, s.a, s.b, s.ra, s.rb));
    float2 e = s.b - s.a;
    float n = length(e);
    e = n > 1e-6 ? e / n : float2(1, 0);
    float2 q = p - s.a;
    if (s.kind < 1.5) return saturate(.5 - (abs(dot(q, e) - n / 2) - n / 2 - s.ra)) * saturate(.5 - (abs(q.x * e.y - q.y * e.x) - s.ra));
    // Кусок заливки: внутри угла с вершиной c, до края ab
    float2 u = s.a - s.c, w = s.b - s.c, z = p - s.c;
    float side = u.x * w.y - u.y * w.x < 0 ? -1 : 1;
    if ((u.x * z.y - u.y * z.x) * side < -.5 * length(u) || (z.x * w.y - z.y * w.x) * side < -.5 * length(w)) return 0;
    float to = (e.x * q.y - e.y * q.x) * side;
    return saturate(.5 + to);
}
float4 whole(uint v : SV_VertexID) : SV_Position { return float4(v & 1 ? 1 : -1, v & 2 ? -1 : 1, 0, 1); }
float4 tinted(float4 at : SV_Position) : SV_Target { return color * Cover.Load(int3(at.xy, 0)); }
float4 stamp(float4 at : SV_Position) : SV_Target { return Ready.Load(int3(at.xy - origin, 0)); }
