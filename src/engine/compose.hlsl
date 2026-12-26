// Сборка кадра. Собирается вместе с программой (fxc), в готовой программе — уже машинный код.
float4 full(uint id : SV_VertexID) : SV_Position {
    return float4(float2((id << 1) & 2, id & 2) * float2(2, -2) + float2(-1, 1), 0, 1);
}

// ---------- Кадр файла → рабочий цвет: RGB BT.709 «как на экране», умноженный на прозрачность
Texture2DArray<float4> P0 : register(t0);   // Y или R
Texture2DArray<float4> P1 : register(t1);   // UV, U или G
Texture2DArray<float4> P2 : register(t2);   // V или B
Texture2DArray<float4> P3 : register(t3);   // прозрачность
SamplerState Exact : register(s0);          // без сглаживания: только чтобы взять четыре отсчёта сразу

cbuffer Convert : register(b0) {
    float4 rowR, rowG, rowB;   // RGB = строка · (Y, U, V, 1)
    int2 size, chroma;         // сколько точек в файле видно: яркость и цвет
    float2 sub, site;          // во сколько раз цвет мельче и где стоит его первая точка
    float unit, alphaMul;      // отсчёт текстуры → доля от наибольшего кода
    int turn, mirror;
    int semi, hasAlpha, curve, wide;
    float peak;                // самое яркое место ролика, в шкале PQ
    int premultiplied, less, pad1;   // less — во сколько раз мельче картинка: 1, 2, 4
};

float4 cubic(float t) {        // Катмулл — Ром
    float a = t * t, b = a * t;
    return float4(-.5 * b + a - .5 * t, 1.5 * b - 2.5 * a + 1, -1.5 * b + 2 * a + .5 * t, .5 * b - .5 * a);
}
float2 chromaAt(int2 c) {
    c = clamp(c, 0, chroma - 1);
    return semi ? P1.Load(int4(c, 0, 0)).rg : float2(P1.Load(int4(c, 0, 0)).r, P2.Load(int4(c, 0, 0)).r);
}
float2 chromaFor(int2 s) {
    float2 sum = 0, lo = 1, hi = 0;
    [branch] if (sub.x == 1 && sub.y == 1) sum = lo = hi = chromaAt(s);
    else {
        float2 at = (s - site) / sub, base = floor(at), f = at - base;
        float4 wx = cubic(f.x), wy = cubic(f.y);
        float2 v[16];
        int2 b = int2(base);
        [branch] if (b.x >= 1 && b.y >= 1 && b.x + 2 < chroma.x && b.y + 2 < chroma.y) {
            // Те же отсчёты, но сразу по четыре: на встроенной видеокарте перевод цвета был самым долгим
            float2 whole;
            float layers;
            P1.GetDimensions(whole.x, whole.y, layers);
            [unroll] for (int k = 0; k < 4; ++k) {
                int2 q = int2(k & 1, k >> 1) * 2;
                float3 at4 = float3((b + q) / whole, 0);           // ровно между четырьмя: b − 1 + q и следующий
                float4 u, w;
                if (semi) { u = P1.GatherRed(Exact, at4); w = P1.GatherGreen(Exact, at4); }
                else { u = P1.GatherRed(Exact, at4); w = P2.GatherRed(Exact, at4); }
                int o = q.y * 4 + q.x;
                v[o] = float2(u.w, w.w); v[o + 1] = float2(u.z, w.z); v[o + 4] = float2(u.x, w.x); v[o + 5] = float2(u.y, w.y);
            }
        } else {
            [unroll] for (int e = 0; e < 16; ++e) v[e] = chromaAt(b + int2(e & 3, e >> 2) - 1);
        }
        [unroll] for (int i = 0; i < 16; ++i) sum += v[i] * wx[i & 3] * wy[i >> 2];
        lo = min(min(v[5], v[6]), min(v[9], v[10]));
        hi = max(max(v[5], v[6]), max(v[9], v[10]));
    }
    return clamp(sum, lo, hi); // без цветных ореолов
}

float3 pqToLight(float3 v) {   // код PQ → доля от 10000 нит
    float3 p = pow(saturate(v), 32 / 2523.);
    return pow(max(p - 3424 / 4096., 0) / (2413 / 128. - 2392 / 128. * p), 16384 / 2610.);
}
float lightToPq(float v) {
    float p = pow(max(v, 0), 2610 / 16384.);
    return pow((3424 / 4096. + 2413 / 128. * p) / (1 + 2392 / 128. * p), 2523 / 32.);
}
float3 hlgToLight(float3 v) {  // BT.2100, экран 1000 нит
    v = saturate(v);
    float3 e = v <= .5 ? v * v / 3 : (exp((v - .55991073) / .17883277) + .28466892) / 12;
    return e * pow(max(dot(e, float3(.2627, .6780, .0593)), 1e-6), .2) * .1;
}
static const float kWhite = 203 / 10000.;            // белое обычного видео, BT.2408
float squeeze(float y) {       // BT.2390: яркость ролика → яркость обычного экрана
    float top = lightToPq(kWhite) / peak, knee = 1.5 * top - .5;
    float e = min(lightToPq(y) / peak, 1);
    if (peak * top >= peak || e <= knee) return pqToLight((e * peak).xxx).x;
    float t = (e - knee) / (1 - knee), a = t * t, b = a * t;
    float r = (2 * b - 3 * a + 1) * knee + (b - 2 * a + t) * (1 - knee) + (-2 * b + 3 * a) * top;
    return pqToLight((r * peak).xxx).x;
}
float soft(float d, float knee) { return d <= knee ? 1 : (knee + (1 - knee) * (1 - exp((knee - d) / (1 - knee)))) / d; }
float3 fitColors(float3 c) {   // цвета, которых нет в BT.709: мягко к серому той же яркости, оттенок прежний
    float y = saturate(dot(c, float3(.2126, .7152, .0722)));
    float hi = max(c.r, max(c.g, c.b)), lo = min(c.r, min(c.g, c.b));
    // Снизу порог почти у края: в тёмном малая прибавка света заметна, и чистые цвета выцвели бы
    return y + (c - y) * min(soft((hi - y) / max(1 - y, 1e-5), .8), soft((y - lo) / max(y, 1e-5), .99));
}
static const float3x3 k2020to709 = { 1.660491, -.587641, -.072850, -.124550, 1.132900, -.008349, -.018151, -.100579, 1.118730 };

// Черновое качество: среднее по квадрату less × less
float3 averaged(int2 s, out float a) {
    float3 sum = 0;
    a = 0;
    [loop] for (int y = 0; y < less; ++y) [loop] for (int x = 0; x < less; ++x) {
        int2 p = min(s * less + int2(x, y), size - 1);
        sum.x += P0.Load(int4(p, 0, 0)).r;
        [branch] if (sub.x == 1 && sub.y == 1) sum.yz += chromaAt(p);
        [branch] if (hasAlpha) a += P3.Load(int4(p, 0, 0)).r;
    }
    a /= less * less;
    sum /= less * less;
    [branch] if (sub.x != 1 || sub.y != 1) {
        float2 at = (s * less + (less - 1) * .5 - site) / sub, base = floor(at), f = at - base;
        int2 c = int2(base);
        sum.yz = lerp(lerp(chromaAt(c), chromaAt(c + int2(1, 0)), f.x), lerp(chromaAt(c + int2(0, 1)), chromaAt(c + 1), f.x), f.y);
    }
    return sum;
}

int2 place(float2 pos, int2 cells) {
    int2 o = int2(pos.xy), s = o;
    if (turn == 90) s = int2(o.y, cells.y - 1 - o.x);
    else if (turn == 180) s = cells - 1 - o;
    else if (turn == 270) s = int2(cells.x - 1 - o.y, o.x);
    if (mirror) s.x = cells.x - 1 - s.x;
    return s;
}
float4 finished(float3 yuv, float alpha) {
    float4 code = float4(yuv * unit, 1);
    float3 c = float3(dot(rowR, code), dot(rowG, code), dot(rowB, code));
    if (curve == 0 && wide) {
        c = fitColors(mul(k2020to709, pow(saturate(c), 2.4)));
        c = pow(saturate(c), 1 / 2.4);
    } else if (curve) {
        float3 l = curve == 1 ? pqToLight(c) : hlgToLight(c);
        float y = dot(l, float3(.2627, .6780, .0593));
        l *= y > 1e-9 ? squeeze(y) / y : 0;
        c = pow(saturate(fitColors(mul(k2020to709, l) / kWhite)), 1 / 2.2);
    }
    float a = hasAlpha ? saturate(alpha * alphaMul) : 1;
    return float4(premultiplied ? c : c * a, a);
}
// Две программы, а не одна с ветками: драйвер готовит их заново под каждый вид файла, и большая готовилась бы секундами
float4 convert(float4 pos : SV_Position) : SV_Target {
    int2 s = place(pos.xy, size);
    return finished(float3(P0.Load(int4(s, 0, 0)).r, chromaFor(s)), hasAlpha ? P3.Load(int4(s, 0, 0)).r : 1);
}
float4 drafted(float4 pos : SV_Position) : SV_Target {
    float a;
    float3 yuv = averaged(place(pos.xy, int2(uint2(size + less - 1) / uint(less))), a);
    return finished(yuv, a);
}

// ---------- Чересстрочное → обычное: строки второго поля достраиваются (способ yadif)
Texture2DArray<float4> Before : register(t1);
Texture2DArray<float4> After : register(t2);
cbuffer Weave : register(b0) { int2 lines; int keep, unused; };   // keep — чётность строк первого поля
float2 px(Texture2DArray<float4> t, int x, int y) {   // в плоскости не больше двух чисел
    // Выход за край — строка того же поля
    if (y < 0) y += 2;
    if (y >= lines.y) y -= 2;
    return t.Load(int4(clamp(x, 0, lines.x - 1), clamp(y, 0, lines.y - 1), 0, 0)).rg;
}
float4 weave(float4 pos : SV_Position) : SV_Target {
    int x = int(pos.x), y = int(pos.y);
    if ((y & 1) == keep) return px(P0, x, y).xyxy;
    // Строки сверху и снизу читаются один раз: иначе драйвер готовит эту программу секундами
    float2 up[7], dn[7];
    [unroll] for (int n = 0; n < 7; ++n) { up[n] = px(P0, x + n - 3, y - 1); dn[n] = px(P0, x + n - 3, y + 1); }
    // Первое поле кадра стоит между вторыми полями прошлого и этого кадра
    float2 c = up[3], e = dn[3];
    float2 was = px(Before, x, y), now = px(P0, x, y), d = (was + now) / 2;
    float2 t0 = abs(was - now) / 2;
    float2 t1 = (abs(px(Before, x, y - 1) - c) + abs(px(Before, x, y + 1) - e)) / 2;
    float2 t2 = (abs(px(After, x, y - 1) - c) + abs(px(After, x, y + 1) - e)) / 2;
    float2 diff = max(t0, max(t1, t2));
    // Вдоль какого наклона строки похожи больше
    float2 guess = (c + e) / 2, best = 0;
    [unroll] for (int k = 2; k <= 4; ++k) best += abs(up[k] - dn[k]);
    best -= 1 / 255.;
    [unroll] for (int side = -1; side <= 1; side += 2) {
        float2 going = 1;
        [unroll] for (int j = 1; j <= 2; ++j) {
            float2 score = 0;
            [unroll] for (int k = 2; k <= 4; ++k) score += abs(up[k + j * side] - dn[k - j * side]);
            going *= score < best;
            guess = lerp(guess, (up[3 + j * side] + dn[3 - j * side]) / 2, going);
            best = lerp(best, score, going);
        }
    }
    float2 b = (px(Before, x, y - 2) + px(P0, x, y - 2)) / 2, f = (px(Before, x, y + 2) + px(P0, x, y + 2)) / 2;
    float2 most = max(d - e, max(d - c, min(b - c, f - e))), least = min(d - e, min(d - c, max(b - c, f - e)));
    diff = max(diff, max(least, -most));
    return clamp(guess, d - diff, d + diff).xyxy;
}

// ---------- Размер и место: фильтр Ланцоша по всем исходным точкам
Texture2D<float4> Image : register(t0);
cbuffer Resize : register(b0) {
    float4 box;        // где картинка на холсте: слева, сверху, справа, снизу
    float2 scale, origin;   // точек холста в точке картинки; где на холсте её ноль
    int4 keepBox;      // какие точки картинки брать: слева, сверху, справа, снизу включительно
    int2 offset;       // холст прохода начинается с этой точки
    float opacity;
    int axis, last, dither;
    int firstRow, pad2;        // первая строка, которая есть после прохода поперёк
    float4 invX, invY; // повёрнутое: точка холста → точка картинки
};
float lanczos(float t) {
    // На целых шагах — ровно 1 и 0: видеокарта округляет вниз, и иначе цвет темнел бы с каждым проходом
    if (abs(t - round(t)) < 2e-5) return round(t) == 0 ? 1 : 0;
    t = abs(t) * 3.14159265;
    return t >= 3 * 3.14159265 ? 0 : 3 * sin(t) * sin(t / 3) / (t * t);
}
float noise(int2 p) {          // ровный шум ±0,36 ступени: точные цвета остаются точными, полос на переходах нет
    return (frac(52.9829189 * frac(dot(float2(p), float2(.06711056, .00583715)))) - .5) * .72 / 255;
}
float4 finish(float4 c, float cover, int2 p) {
    c *= cover * opacity;
    if (dither) c.rgb += noise(p);
    return c;
}
float4 resize(float4 pos : SV_Position) : SV_Target {
    int2 p = int2(pos.xy) + offset;
    float s = axis ? scale.y : scale.x, k = min(s, 1);
    float at = ((axis ? p.y : p.x) + .5 - (axis ? origin.y : origin.x)) / s;
    int lo = axis ? keepBox.y : keepBox.x, hi = axis ? keepBox.w : keepBox.z;
    int from = int(ceil(at - 3 / k - .5)), to = int(floor(at + 3 / k - .5));
    float4 sum = 0, least = 1e9, most = -1e9;
    float all = 0;
    [loop] for (int i = from; i <= to; ++i) {
        float t = (i + .5 - at) * k, w = lanczos(t);
        int j = clamp(i, lo, hi);
        float4 v = Image.Load(axis ? int3(p.x, j - firstRow, 0) : int3(j, p.y, 0));
        sum += v * w;
        all += w;
        if (abs(t) < 1) { least = min(least, v); most = max(most, v); }
    }
    float4 c = clamp(sum / all, least, most);   // без светлых ореолов на краях
    if (!last) return c;
    float2 cover = saturate(min(p + 1, box.zw) - max(p, box.xy));
    return finish(c, cover.x * cover.y, p);
}
// Размер прежний и точки на своих местах: Ланцош дал бы ровно то же самое
float4 copied(float4 pos : SV_Position) : SV_Target {
    int2 p = int2(pos.xy);
    float2 cover = saturate(min(p + 1, box.zw) - max(p, box.xy));
    return finish(Image.Load(int3(clamp(p - int2(round(origin)), keepBox.xy, keepBox.zw), 0)), cover.x * cover.y, p);
}
// ---------- Для кодировщика: BT.709, 16–235; цвет вдвое мельче, его точка — над левой из пары
float4 seen(int2 p) {
    uint w, h;
    Image.GetDimensions(w, h);
    return Image.Load(int3(clamp(p, 0, int2(w, h) - 1), 0));       // чуть ярче белого и темнее чёрного в видео бывает: не обрезаем
}
static const float3 kLuma = float3(.2126, .7152, .0722);
cbuffer Packing : register(b0) {
    float mul;                 // 1 — 8 бит, 4 — 10 бит
    float unit8;               // код → отсчёт текстуры
    float grain;               // лёгкий шум: на градиентах без него видны полосы
    float whole;               // 10 бит лежат в 16: младшие шесть должны быть нулями
    float2 cell;               // сколько точек яркости на одну цветовую: 2×2, 2×1 или 1×1
    float straight;            // цвет без умножения на прозрачность: так его хранят ProRes 4444 и VP9
};
float2 coded(float2 code, int2 p) {
    code = code * mul + noise(p) * 255 * grain;
    if (whole) code = floor(code + .5);
    return code * unit8;
}
float3 bare(float4 c) { return straight ? c.a > 0 ? c.rgb / c.a : 0 : c.rgb; }
float luma(float4 pos : SV_Position) : SV_Target { int2 p = int2(pos.xy); return coded((16 + 219 * dot(bare(seen(p)), kLuma)).xx, p).x; }
float2 paired(float4 pos : SV_Position) : SV_Target {
    int2 p = int2(pos.xy) * int2(cell);
    float4 sum = 0;                // прозрачные соседи цвета не дают: иначе у краёв тёмная каёмка
    float side = cell.x > 1 ? 1 : 0;
    [unroll] for (int y = 0; y < 2; ++y) if (y < cell.y) sum += side * (seen(p + int2(-1, y)) + seen(p + int2(1, y))) + 2 * seen(p + int2(0, y));
    float3 c = bare(sum / (cell.y * (2 + 2 * side)));
    float l = dot(c, kLuma);
    return coded(128 + 224 * float2((c.b - l) / 1.8556, (c.r - l) / 1.5748), int2(pos.xy));
}
float veil(float4 pos : SV_Position) : SV_Target { return saturate(Image.Load(int3(int2(pos.xy), 0)).a); }

float4 turned(float4 pos : SV_Position) : SV_Target {
    float2 q = pos.xy, at = float2(dot(invX.xy, q) + invX.z, dot(invY.xy, q) + invY.z);
    // box здесь — в точках картинки, scale — точек холста в точке картинки
    float2 inside = saturate((at - box.xy) * scale + .5) * saturate((box.zw - at) * scale + .5);
    float cover = inside.x * inside.y;
    if (cover <= 0) return 0;
    int2 base = int2(floor(at - .5));
    float2 f = at - .5 - base;
    float wx[6], wy[6];
    float sx = 0, sy = 0;
    [unroll] for (int i = 0; i < 6; ++i) { wx[i] = lanczos(i - 2 - f.x); wy[i] = lanczos(i - 2 - f.y); sx += wx[i]; sy += wy[i]; }
    // Порядок и границы — как у двух проходов без поворота: резкость не скачет, когда угол проходит через ноль
    float4 sum = 0, least = 1e9, most = -1e9;
    [unroll] for (int y = 0; y < 6; ++y) {
        float4 row = 0, lo = 1e9, hi = -1e9;
        [unroll] for (int x = 0; x < 6; ++x) {
            float4 v = Image.Load(int3(clamp(base + int2(x - 2, y - 2), keepBox.xy, keepBox.zw), 0));
            row += v * wx[x];
            if (x == 2 || x == 3) { lo = min(lo, v); hi = max(hi, v); }
        }
        row = clamp(row / sx, lo, hi);
        sum += row * wy[y];
        if (y == 2 || y == 3) { least = min(least, row); most = max(most, row); }
    }
    return finish(clamp(sum / sy, least, most), cover, int2(pos.xy));
}
