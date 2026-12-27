#include "statescan.h"
#include <algorithm>
#include <cmath>
#include <vector>
#if defined(_M_X64)
#include <intrin.h>
#include <immintrin.h>
#define LAS_AVX2 1
#endif

namespace neuro {

bool fastScan() {
#ifdef LAS_AVX2
    static const bool yes = [] {
        int r[4];
        __cpuid(r, 0);
        if (r[0] < 7) return false;
        __cpuid(r, 1);
        if (!(r[2] >> 12 & 1) || !(r[2] >> 27 & 1) || (_xgetbv(0) & 6) != 6) return false;     // FMA, и Windows хранит эти регистры
        __cpuidex(r, 7, 0);
        return (r[1] >> 5 & 1) != 0;
    }();
    return yes;
#else
    return false;
#endif
}

namespace {
#ifdef LAS_AVX2
// 2^x: пятая степень, ошибка около 1,5 · 10⁻⁷
inline __m256 power2(__m256 x) {
    x = _mm256_max_ps(_mm256_set1_ps(-126.f), _mm256_min_ps(_mm256_set1_ps(127.f), x));
    const __m256 whole = _mm256_floor_ps(x), f = _mm256_sub_ps(x, whole);
    __m256 p = _mm256_set1_ps(1.8775767e-3f);
    p = _mm256_fmadd_ps(p, f, _mm256_set1_ps(8.9893397e-3f));
    p = _mm256_fmadd_ps(p, f, _mm256_set1_ps(5.5826318e-2f));
    p = _mm256_fmadd_ps(p, f, _mm256_set1_ps(2.4015361e-1f));
    p = _mm256_fmadd_ps(p, f, _mm256_set1_ps(6.9315308e-1f));
    p = _mm256_fmadd_ps(p, f, _mm256_set1_ps(1.f));
    return _mm256_mul_ps(p, _mm256_castsi256_ps(_mm256_slli_epi32(_mm256_add_epi32(_mm256_cvtps_epi32(whole), _mm256_set1_epi32(127)), 23)));
}
// ln(1 + x) при x ≥ 0: разложение Cephes; поправка возвращает то, что пропало при сложении с единицей
inline __m256 log1(__m256 x) {
    const __m256 one = _mm256_set1_ps(1.f), s = _mm256_add_ps(one, x), lost = _mm256_div_ps(_mm256_sub_ps(x, _mm256_sub_ps(s, one)), s);
    const __m256i bits = _mm256_castps_si256(s);
    __m256 e = _mm256_cvtepi32_ps(_mm256_sub_epi32(_mm256_srli_epi32(bits, 23), _mm256_set1_epi32(126)));
    __m256 m = _mm256_castsi256_ps(_mm256_or_si256(_mm256_and_si256(bits, _mm256_set1_epi32(0x007fffff)), _mm256_set1_epi32(0x3f000000)));       // 0,5…1
    const __m256 low = _mm256_cmp_ps(m, _mm256_set1_ps(.707106781f), _CMP_LT_OQ);
    e = _mm256_sub_ps(e, _mm256_and_ps(low, one));
    m = _mm256_sub_ps(_mm256_add_ps(m, _mm256_and_ps(low, m)), one);
    const __m256 z = _mm256_mul_ps(m, m);
    __m256 p = _mm256_set1_ps(7.0376836292e-2f);
    for (const float c : {-1.1514610310e-1f, 1.1676998740e-1f, -1.2420140846e-1f, 1.4249322787e-1f, -1.6668057665e-1f, 2.0000714765e-1f, -2.4999993993e-1f, 3.3333331174e-1f}) p = _mm256_fmadd_ps(p, m, _mm256_set1_ps(c));
    p = _mm256_mul_ps(_mm256_mul_ps(p, m), z);
    p = _mm256_fmadd_ps(e, _mm256_set1_ps(-2.12194440e-4f), p);
    p = _mm256_fnmadd_ps(_mm256_set1_ps(.5f), z, p);
    return _mm256_add_ps(_mm256_fmadd_ps(e, _mm256_set1_ps(.693359375f), _mm256_add_ps(m, p)), lost);
}

void steps(const ScanJob &j, const float *p, float *to, std::int64_t c, std::int64_t end) {
    const std::int64_t n = j.channels;
    for (; c + 8 <= end; c += 8) {
        __m256 v = _mm256_loadu_ps(j.bias + c);
        for (std::int64_t k = 0; k < j.rank; ++k) v = _mm256_fmadd_ps(_mm256_set1_ps(p[k]), _mm256_loadu_ps(j.weight + k * n + c), v);
        // softplus: у больших чисел это само число
        const __m256 far_ = _mm256_cmp_ps(v, _mm256_set1_ps(30.f), _CMP_GT_OQ), x = power2(_mm256_mul_ps(_mm256_min_ps(v, _mm256_set1_ps(30.f)), _mm256_set1_ps(1.4426950408889634f)));
        _mm256_storeu_ps(to + c, _mm256_blendv_ps(log1(x), v, far_));
    }
    for (; c < end; ++c) {
        float v = j.bias[c];
        for (std::int64_t k = 0; k < j.rank; ++k) v += p[k] * j.weight[k * n + c];
        to[c] = v > 30 ? v : std::log1p(std::exp(v));
    }
}
void rowFast(const ScanJob &j, std::int64_t row, std::int64_t from, std::int64_t to) {
    const std::int64_t n = j.channels, wide = j.rank + 2 * kScanStates;
    thread_local std::vector<float> state, step;
    state.assign(std::size_t(n) * kScanStates, 0.f);
    step.resize(std::size_t(n));
    for (std::int64_t i = 0; i < j.frames; ++i) {
        const std::int64_t t = row * j.frames + (j.backwards ? j.frames - 1 - i : i);
        const float *u = j.u + t * n, *p = j.params + t * wide;
        float *y = j.y + t * n;
        steps(j, p, step.data(), from, to);
        const __m256 b0 = _mm256_loadu_ps(p + j.rank), b1 = _mm256_loadu_ps(p + j.rank + 8), c0 = _mm256_loadu_ps(p + j.rank + 16), c1 = _mm256_loadu_ps(p + j.rank + 24);
        for (std::int64_t c = from; c < to; ++c) {
            float *h = state.data() + c * kScanStates;
            const float *r = j.rate + c * kScanStates;
            const __m256 s = _mm256_set1_ps(step[std::size_t(c)]), drive = _mm256_set1_ps(step[std::size_t(c)] * u[c]);
            const __m256 h0 = _mm256_fmadd_ps(power2(_mm256_mul_ps(s, _mm256_loadu_ps(r))), _mm256_loadu_ps(h), _mm256_mul_ps(drive, b0));
            const __m256 h1 = _mm256_fmadd_ps(power2(_mm256_mul_ps(s, _mm256_loadu_ps(r + 8))), _mm256_loadu_ps(h + 8), _mm256_mul_ps(drive, b1));
            _mm256_storeu_ps(h, h0);
            _mm256_storeu_ps(h + 8, h1);
            const __m256 o = _mm256_fmadd_ps(h0, c0, _mm256_mul_ps(h1, c1));
            const __m128 q = _mm_add_ps(_mm256_castps256_ps128(o), _mm256_extractf128_ps(o, 1)), d = _mm_add_ps(q, _mm_movehl_ps(q, q));
            y[c] = _mm_cvtss_f32(_mm_add_ss(d, _mm_shuffle_ps(d, d, 1))) + u[c] * j.skip[c];
        }
    }
}
#endif

void rowPlain(const ScanJob &j, std::int64_t row, std::int64_t from, std::int64_t to) {
    const std::int64_t n = j.channels, wide = j.rank + 2 * kScanStates;
    std::vector<float> state(std::size_t(n) * kScanStates, 0.f);
    for (std::int64_t i = 0; i < j.frames; ++i) {
        const std::int64_t t = row * j.frames + (j.backwards ? j.frames - 1 - i : i);
        const float *u = j.u + t * n, *p = j.params + t * wide, *b = p + j.rank, *out = b + kScanStates;
        for (std::int64_t c = from; c < to; ++c) {
            float v = j.bias[c];
            for (std::int64_t k = 0; k < j.rank; ++k) v += p[k] * j.weight[k * n + c];
            const float step = v > 30 ? v : std::log1p(std::exp(v));
            float *h = state.data() + c * kScanStates, sum = u[c] * j.skip[c];
            for (int s = 0; s < kScanStates; ++s) {
                h[s] = std::exp2(step * j.rate[c * kScanStates + s]) * h[s] + step * u[c] * b[s];
                sum += h[s] * out[s];
            }
            j.y[t * n + c] = sum;
        }
    }
}
}  // namespace

void scanRow(const ScanJob &j, std::int64_t row, std::int64_t from, std::int64_t to, bool fast) {
#ifdef LAS_AVX2
    if (fast) return rowFast(j, row, from, to);
#endif
    static_cast<void>(fast);
    rowPlain(j, row, from, to);
}

}  // namespace neuro
