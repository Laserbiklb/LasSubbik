#include "meter.h"
#include <algorithm>
#include <cmath>

namespace sound {
namespace {
constexpr int kStep = 4800;
constexpr double kQuiet = 1.1724653045822963e-7;   // средний квадрат громкости −70 LUFS
double lufs(double square) { return -0.691 + 10 * std::log10(square); }

// Приложение 2 стандарта: четыре фазы по 12 коэффициентов; вторые две — те же задом наперёд
constexpr float kPhase[2][12] = {
    {.0017089843750f, .0109863281250f, -.0196533203125f, .0332031250000f, -.0594482421875f, .1373291015625f, .9721679687500f, -.1022949218750f, .0476074218750f, -.0266113281250f, .0148925781250f, -.0083007812500f},
    {-.0291748046875f, .0292968750000f, -.0517578125000f, .0891113281250f, -.1665039062500f, .4650878906250f, .7797851562500f, -.2003173828125f, .1015625000000f, -.0582275390625f, .0330810546875f, -.0189208984375f}};

// Новый отсчёт встаёт в строку; ответ — наибольшее из четырёх точек между шестым и седьмым с конца
float beyond(std::array<float, 24> &line, int at, float v) {
    line[std::size_t(at)] = line[std::size_t(at) + 12] = v;
    const float *l = line.data() + at + 1;                 // от старого к новому
    float p[4]{};
    for (int k = 0; k < 12; ++k) {
        p[0] += l[k] * kPhase[0][k];
        p[1] += l[k] * kPhase[1][k];
        p[2] += l[k] * kPhase[1][11 - k];
        p[3] += l[k] * kPhase[0][11 - k];
    }
    return std::max({std::abs(p[0]), std::abs(p[1]), std::abs(p[2]), std::abs(p[3])});
}
}  // namespace

float Between::next(const float *s) {
    float r = 0;
    for (std::size_t c = 0; c < 2; ++c) {
        r = std::max(r, beyond(m_line[c], m_at, s[c]));
        r = std::max(r, std::abs(m_line[c][std::size_t(m_at) + 7]));      // и сам отсчёт
    }
    m_at = (m_at + 1) % 12;
    return r;
}

void Loudness::add(const float *s, int count) {
    for (int i = 0; i < count; ++i) {
        for (int c = 0; c < 2; ++c) {
            const float v = s[i * 2 + c];
            m_peak = std::max(m_peak, double(std::abs(v)));
            auto &z = m_filter[c].z;
            const double x = v;
            const double a = 1.53512485958697 * x + z[0];
            z[0] = -2.69169618940638 * x + 1.69065929318241 * a + z[1];
            z[1] = 1.19839281085285 * x - .73248077421585 * a;
            const double b = a + z[2];
            z[2] = -2 * a + 1.99004745483398 * b + z[3];
            z[3] = a - .99007225036621 * b;
            m_sum += b * b;
            if (!m_true) continue;
            m_between = std::max(m_between, double(beyond(m_line[std::size_t(c)], m_at, v)));
        }
        if (m_true) m_at = (m_at + 1) % 12;
        if (++m_count == kStep) {
            m_steps.push_back(float(m_sum / kStep));
            m_sum = 0;
            m_count = 0;
            for (auto &f : m_filter) for (double &z : f.z) if (std::abs(z) < 1e-20) z = 0;     // хвост в тишине не тормозит процессор
        }
    }
}

std::optional<double> Loudness::now() const {
    const std::size_t n = std::min<std::size_t>(m_steps.size(), 30);
    if (n < 4) return {};
    double sum = 0;
    for (std::size_t i = m_steps.size() - n; i < m_steps.size(); ++i) sum += m_steps[i];
    sum /= double(n);
    if (sum < kQuiet) return {};
    return lufs(sum);
}

std::optional<double> Loudness::whole() const {
    double least = kQuiet;
    for (int pass = 0;; ++pass) {
        double sum = 0;
        std::int64_t n = 0;
        for (std::size_t i = 3; i < m_steps.size(); ++i) {
            const double v = (double(m_steps[i - 3]) + m_steps[i - 2] + m_steps[i - 1] + m_steps[i]) / 4;
            if (v > least) { sum += v; ++n; }
        }
        if (!n) return {};
        sum /= double(n);
        if (pass) return sum < kQuiet ? std::optional<double>() : lufs(sum);
        least = std::max(kQuiet, sum / 10);
    }
}

void Needle::step(double peak, double seconds, bool playing) {
    const double fall = (playing ? 24 : (kTop - kFloor) / .3) * seconds;
    const double now = playing && peak > 0 ? std::clamp(20 * std::log10(peak), kFloor, kTop) : kFloor;
    if (playing && peak > 1) m_over = true;
    m_level = std::max({now, m_level - fall, kFloor});
    if (m_level >= m_mark) { m_mark = m_level; m_age = 0; return; }
    // Черта ждёт 1,5 с, остаток шага уже падает
    const double late = playing ? std::clamp(m_age + seconds - 1.5, 0., seconds) : seconds;
    m_age += seconds;
    m_mark = std::max({m_mark - fall * (seconds > 0 ? late / seconds : 0), m_level, kFloor});
}

}  // namespace sound
