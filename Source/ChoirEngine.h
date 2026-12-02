// Motor del coro: C++ puro (sin JUCE). Detección de tono (YIN) + TD-PSOLA + armonías + sala.
#pragma once
#include <vector>
#include <cmath>
#include <algorithm>
#include <random>
#include <functional>

namespace choir {
constexpr double kPi = 3.14159265358979323846;

struct Settings {
    int   key = 0;              // 0=Do ... 11=Si
    bool  minorKey = false;
    int   voices = 12;          // 4..24
    int   arrangement = 2;      // 0=unísono, 1=tres voces, 2=gospel completo
    float humanize = 0.5f;      // 0..1
    float width = 0.8f;         // 0..1
    float room = 0.3f;          // 0..1
    float leadLevel = 0.35f;    // 0..1 voz original
    unsigned seed = 7;
};
struct Stereo { std::vector<float> left, right; };

// ---------- Tono (YIN). Devuelve Hz por salto; 0 = sin tono ----------
inline std::vector<float> detectPitch(const std::vector<float>& x, double sr, int hop)
{
    const int maxLag = int(sr / 70.0), minLag = int(sr / 1000.0), win = maxLag;
    const int n = int(x.size()), frames = n / hop + 1;
    std::vector<float> f0(frames, 0.f), d(maxLag + 1);
    auto at = [&](int i) { return (i >= 0 && i < n) ? x[i] : 0.f; };
    for (int f = 0; f < frames; ++f) {
        const int start = f * hop - (win + maxLag) / 2;
        double energy = 0;
        for (int i = 0; i < win; ++i) energy += double(at(start+i)) * at(start+i);
        if (std::sqrt(energy / win) < 0.004) continue;
        double running = 0; d[0] = 1.f;
        for (int lag = 1; lag <= maxLag; ++lag) {
            double s = 0;
            for (int i = 0; i < win; i += 2) { const double e = at(start+i) - at(start+i+lag); s += e*e; }
            running += s;
            d[lag] = running > 0 ? float(s * lag / running) : 1.f;
        }
        int best = -1;
        for (int lag = std::max(2, minLag); lag < maxLag; ++lag)
            if (d[lag] < 0.18f) {
                while (lag + 1 < maxLag && d[lag+1] < d[lag]) ++lag;
                best = lag; break;
            }
        if (best < 0) continue;
        const float a = d[best-1], b = d[best], c = d[best+1], den = a - 2*b + c;
        const float frac = std::abs(den) > 1e-9f ? 0.5f * (a - c) / den : 0.f;
        f0[f] = float(sr / (best + frac));
    }
    auto med = f0;                       // mediana de 5 para quitar saltos sueltos
    for (int f = 2; f + 2 < frames; ++f) {
        float w[5] = { f0[f-2], f0[f-1], f0[f], f0[f+1], f0[f+2] };
        std::sort(w, w + 5); med[f] = w[2];
    }
    return med;
}

// ---------- Armonía dentro de la escala ----------
// Semitonos que hay que mover cada cuadro para subir/bajar "steps" grados de la escala.
inline std::vector<float> harmonyShift(const std::vector<float>& f0, int key, bool isMinor, int steps)
{
    static const int maj[7] = {0,2,4,5,7,9,11}, mnr[7] = {0,2,3,5,7,8,10};
    const int* sc = isMinor ? mnr : maj;
    auto note = [&](int degree) {
        int oct = degree >= 0 ? degree / 7 : -((-degree + 6) / 7);
        return key + 12 * oct + sc[degree - 7 * oct];
    };
    std::vector<float> out(f0.size(), 0.f);
    int held = -1000;
    for (size_t i = 0; i < f0.size(); ++i) {
        if (f0[i] <= 0) { held = -1000; if (i) out[i] = out[i-1]; continue; }
        const double midi = 69 + 12 * std::log2(f0[i] / 440.0);
        int nearest = 0; double bd = 1e9;
        for (int deg = -7; deg < 80; ++deg) {
            const double dist = std::abs(midi - note(deg));
            if (dist < bd) { bd = dist; nearest = deg; }
        }
        // histéresis: no cambia de nota por vibrato entre dos grados
        if (held == -1000 || std::abs(midi - note(held)) > bd + 0.35) held = nearest;
        out[i] = float(note(held + steps) - note(held));
    }
    return out;
}

// ---------- Marcas de periodo ----------
struct Mark { int pos; float period; bool voiced; };
inline std::vector<Mark> findMarks(const std::vector<float>& x, const std::vector<float>& f0, double sr, int hop)
{
    std::vector<Mark> m;
    const int n = int(x.size()), uv = int(sr * 0.005);
    int pos = 0; bool prevVoiced = false;
    while (pos < n) {
        const float f = f0[std::min(int(f0.size()) - 1, pos / hop)];
        if (f <= 0) { m.push_back({pos, float(uv), false}); pos += uv; prevVoiced = false; continue; }
        const float T = float(sr / f);
        const int from = prevVoiced ? pos - int(T * 0.2f) : pos;
        const int to   = prevVoiced ? pos + int(T * 0.2f) : pos + int(T);
        int peak = std::min(pos, n - 1); float pv = -1e9f;
        for (int i = std::max(0, from); i <= std::min(n - 1, to); ++i)
            if (x[i] > pv) { pv = x[i]; peak = i; }
        if (!m.empty() && peak <= m.back().pos) peak = pos;
        m.push_back({peak, T, true});
        pos = peak + std::max(8, int(T));
        prevVoiced = true;
    }
    return m;
}

// ---------- Una voz: TD-PSOLA con tono, timbre (formantes) y tiempo propios ----------
inline std::vector<float> renderVoice(const std::vector<float>& x, const std::vector<Mark>& marks,
    const std::vector<float>& shift, double sr, int hop, float formant,
    float detuneCents, float delaySec, float humanize, unsigned seed, size_t outLen)
{
    std::vector<float> y(outLen, 0.f), w(outLen, 0.f);
    if (marks.empty()) return y;
    std::mt19937 rng(seed);
    std::uniform_real_distribution<double> u(0.0, 1.0);
    const double p1 = u(rng)*2*kPi, p2 = u(rng)*2*kPi, p3 = u(rng)*2*kPi;
    const double vibRate = 4.6 + 1.4*u(rng), vibCents = (4 + 14*u(rng)) * humanize;
    const double driftRate = 0.15 + 0.35*u(rng);
    const int n = int(x.size());
    auto read = [&](double i) -> float {
        const int k = int(std::floor(i));
        if (k < 0 || k + 1 >= n) return 0.f;
        const float fr = float(i - k);
        return x[k] + fr * (x[k+1] - x[k]);
    };
    double t = 0; size_t mi = 0;
    while (t < double(outLen)) {
        const double sec = t / sr;
        const double delay = (delaySec + 0.008 * humanize * std::sin(2*kPi*driftRate*sec + p2)) * sr;
        const double src = t - std::max(0.0, delay);
        if (src < 0) { t += sr * 0.005; continue; }
        if (src >= n) break;
        while (mi + 1 < marks.size() && std::abs(marks[mi+1].pos - src) <= std::abs(marks[mi].pos - src)) ++mi;
        while (mi > 0 && std::abs(marks[mi-1].pos - src) < std::abs(marks[mi].pos - src)) --mi;
        const Mark& mk = marks[mi];
        double ratio = 1.0, form = 1.0;
        if (mk.voiced) {
            const int fi = std::min(int(shift.size()) - 1, mk.pos / hop);
            const double cents = detuneCents + vibCents * std::sin(2*kPi*vibRate*sec + p1)
                               + 6.0 * humanize * std::sin(2*kPi*driftRate*1.7*sec + p3);
            ratio = std::pow(2.0, (shift[fi] + cents / 100.0) / 12.0);
            form = formant;
        }
        const double half = mk.period / form;
        const int h = int(half);
        for (int k = -h; k <= h; ++k) {
            const long o = long(t) + k;
            if (o < 0 || o >= long(outLen)) continue;
            const float win = float(0.5 + 0.5 * std::cos(kPi * k / (half + 1)));
            y[o] += win * read(mk.pos + k * form);
            w[o] += win;
        }
        t += std::max(8.0, double(mk.period) / ratio);
    }
    for (size_t i = 0; i < outLen; ++i) if (w[i] > 1.f) y[i] /= w[i];
    return y;
}

// ---------- Sala (reverb tipo Schroeder/Freeverb) ----------
inline void applyRoom(Stereo& s, double sr, float amount)
{
    if (amount <= 0) return;
    const int combs[8] = {1116,1188,1277,1356,1422,1491,1557,1617}, aps[4] = {556,441,341,225};
    const size_t n = s.left.size();
    std::vector<float> in(n);
    for (size_t i = 0; i < n; ++i) in[i] = 0.015f * (s.left[i] + s.right[i]);
    for (int ch = 0; ch < 2; ++ch) {
        std::vector<float> wet(n, 0.f);
        for (int c : combs) {
            std::vector<float> buf(size_t((c + ch*23) * sr / 44100.0), 0.f);
            size_t p = 0; float lp = 0;
            for (size_t i = 0; i < n; ++i) {
                const float o = buf[p]; lp = o * 0.7f + lp * 0.3f;
                buf[p] = in[i] + lp * 0.86f; wet[i] += o; p = (p + 1) % buf.size();
            }
        }
        for (int a : aps) {
            std::vector<float> buf(size_t((a + ch*23) * sr / 44100.0), 0.f);
            size_t p = 0;
            for (size_t i = 0; i < n; ++i) {
                const float b = buf[p], o = b - wet[i];
                buf[p] = wet[i] + b * 0.5f; wet[i] = o; p = (p + 1) % buf.size();
            }
        }
        auto& dst = ch == 0 ? s.left : s.right;
        for (size_t i = 0; i < n; ++i) dst[i] = dst[i] * (1.f - 0.4f*amount) + wet[i] * amount * 1.6f;
    }
}

// ---------- Coro completo ----------
inline Stereo render(const std::vector<float>& input, double sr, const Settings& st,
                     std::function<bool(float)> progress = {})
{
    Stereo out;
    if (input.empty() || sr <= 0) return out;
    const int hop = std::max(1, int(sr * 0.005));
    const auto f0 = detectPitch(input, sr, hop);
    const auto marks = findMarks(input, f0, sr, hop);
    const size_t len = input.size() + size_t(sr * (st.room > 0 ? 2.5 : 0.1));
    out.left.assign(len, 0.f); out.right.assign(len, 0.f);

    // Grados de la escala: 0=melodía, +2=tercera arriba, +4=quinta, -3=cuarta abajo, -5=sexta abajo, -7=octava abajo
    std::vector<int> parts = {0};
    if (st.arrangement == 1) parts = {0, 2, -3};
    if (st.arrangement == 2) parts = {0, 2, -3, 4, -5, -7};
    std::vector<std::vector<float>> shifts;
    for (int p : parts) shifts.push_back(harmonyShift(f0, st.key, st.minorKey, p));

    std::mt19937 rng(st.seed);
    std::uniform_real_distribution<float> u(-1.f, 1.f);
    const int voices = std::clamp(st.voices, 4, 24);
    for (int v = 0; v < voices; ++v) {
        if (progress && !progress(float(v) / voices)) return Stereo{};
        const int p = v % int(parts.size()), deg = parts[p];
        const float base = deg > 0 ? 1.06f : deg < 0 ? 0.95f : 1.0f;
        const float formant = base + 0.07f * u(rng);
        const float detune = u(rng) * (5.f + 14.f * st.humanize);
        const float delay = 0.004f + std::abs(u(rng)) * (0.008f + 0.035f * st.humanize);
        const auto y = renderVoice(input, marks, shifts[p], sr, hop, formant, detune, delay,
                                   st.humanize, st.seed * 131 + v, len);
        float pan = (float(v) / float(voices - 1)) * 2.f - 1.f;
        pan = std::clamp((v % 2 ? -pan : pan) * st.width, -1.f, 1.f);
        const double ang = (pan + 1.0) * kPi / 4.0;
        const float level = (deg == 0 ? 1.0f : deg == 4 ? 0.65f : 0.8f) / std::sqrt(float(voices));
        const float gl = float(std::cos(ang)) * level, gr = float(std::sin(ang)) * level;
        for (size_t i = 0; i < len; ++i) { out.left[i] += y[i]*gl; out.right[i] += y[i]*gr; }
    }
    for (size_t i = 0; i < input.size(); ++i) {
        out.left[i] += input[i] * st.leadLevel * 0.7f;
        out.right[i] += input[i] * st.leadLevel * 0.7f;
    }
    applyRoom(out, sr, st.room);
    float peak = 0;
    for (size_t i = 0; i < len; ++i) peak = std::max({peak, std::abs(out.left[i]), std::abs(out.right[i])});
    if (peak > 1e-6f) { const float g = 0.89f / peak; for (size_t i = 0; i < len; ++i) { out.left[i]*=g; out.right[i]*=g; } }
    if (progress) progress(1.f);
    return out;
}
} // namespace choir
