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
