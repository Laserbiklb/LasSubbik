// Маски «Чистки кадра» на холсте. Смешивание — «сколько положить» и «сколько прежнего убрать» по отдельности.
Texture2D<float> Soft : register(t0);
Texture2D<float> Hard : register(t1);
Texture2D<float4> Under : register(t2);        // видео до этой маски
Texture2D<float4> Blurred : register(t3);      // кусок размытого видео
SamplerState Smooth : register(s0);            // за краем — ноль
cbuffer Args : register(b0) {
    float2 origin, turn;                       // левый верхний угол мягкой картинки на холсте; косинус и синус поворота вокруг него
    float2 softSize; float step; int plain;    // plain — точка в точку
    int2 hardAt, regionAt;
    float4 color;                              // умножен на прозрачность
};
struct Out { float4 add : SV_Target0; float4 off : SV_Target1; };

float4 whole(uint v : SV_VertexID) : SV_Position { return float4(v & 1 ? 3 : -1, v & 2 ? -3 : 1, 0, 1); }
float soft(float2 p) {
    float2 d = p - origin;
    float r = Soft.SampleLevel(Smooth, float2(d.x * turn.x + d.y * turn.y, d.y * turn.x - d.x * turn.y) / step / softSize, 0);
    if (plain) r = Soft.Load(int3(floor(d), 0));
    return r;
}
Out both(float4 add, float off) { Out o; o.add = add; o.off = off; return o; }

Out tinted(float4 at : SV_Position) {
    const float s = soft(at.xy);
    if (regionAt.x > 0 && s > 0) {                     // край маски: рядом её уже нет
        const float r = regionAt.x;
        const float near_ = min(min(soft(at.xy + float2(r, 0)), soft(at.xy - float2(r, 0))), min(soft(at.xy + float2(0, r)), soft(at.xy - float2(0, r))));
        if (s >= .5 && near_ < .5) return both(float4(1, 1, 1, 1) * .9, .9);
    }
    return both(color * s, color.a * s);
}
Out hazed(float4 at : SV_Position) { float s = soft(at.xy); return both(Blurred.Load(int3(int2(at.xy) - regionAt, 0)) * s, s); }
// Над видео лежит что-то ещё: по чёткой форме оно стирается, а видео под ним меняется и рядом с ней
Out bared(float4 at : SV_Position) {
    int2 p = int2(at.xy);
    float h = Hard.Load(int3(p - hardAt, 0));
    return both(Under.Load(int3(p, 0)) * h, h);
}
Out cleaned(float4 at : SV_Position) {
    int2 p = int2(at.xy);
    float h = Hard.Load(int3(p - hardAt, 0)), s = soft(at.xy);
    float4 v = Under.Load(int3(p, 0));
    return both(lerp(v, Blurred.Load(int3(p - regionAt, 0)), s) - (1 - h) * v, h);
}
// Дорисованный кусок: растянут на свой прямоугольник, по краям — крайние точки. origin и softSize — где он на этом холсте
Out patched(float4 at : SV_Position) {
    float2 size;
    Blurred.GetDimensions(size.x, size.y);
    float2 p = clamp((at.xy - origin) / softSize * size, .5, size - .5);
    return both(float4(Blurred.SampleLevel(Smooth, p / size, 0).rgb, 1), 1);
}
