// Motor del coro: C++ puro (sin JUCE). Detección de tono (YIN) + TD-PSOLA + armonías + sala.
#pragma once
#include <vector>
#include <cmath>
#include <algorithm>
#include <random>
#include <functional>

namespace choir {
constexpr double kPi = 3.14159265358979323846;

enum { Soprano = 0, Alto, Tenor, Baritone, NumSections };

struct Note { double start, end; int pitch; };      // segundos desde el inicio de la toma

struct SectionInput {
    std::vector<float> take;    // toma propia (vacía = se deriva de la toma principal)
    std::vector<Note> notes;    // melodía escrita (vacía = armonía automática)
    float level = 1.f;          // 0..1.25; 0 = sección apagada
};
enum { Close = 0, Bright, Dark };

struct Settings {
    int   key = 0;              // 0=Do ... 11=Si
    bool  minorKey = false;
    bool  harmony = true;       // false = todos cantan la melodía, cada quien en su octava
    int   voices = 4;           // cantantes por sección, 1..8
    float humanize = 0.5f, width = 0.8f, room = 0.3f, leadLevel = 0.f;
    int   ambience = Bright;    // carácter de la sala
    float brightDb = 0.f;       // realce de agudos, 0..8 dB
    float lowCutHz = 0.f;       // corte de graves; 20 o menos = apagado
    unsigned seed = 7;
};
// Rango cómodo de cada sección (MIDI) y tamaño relativo de su tracto vocal
struct Range { int lo, hi, centre; float tract; };
inline Range sectionRange(int s)
{
    static const Range r[NumSections] = { {60, 81, 70, 1.18f}, {55, 74, 65, 1.13f},
                                          {48, 69, 60, 1.02f}, {41, 64, 53, 0.96f} };
    return r[s];
}
struct Stereo { std::vector<float> left, right; };
// Mezcla y pistas (S, A, T, B y voz original). Las pistas suman exactamente la mezcla; vacía = no suena.
struct Choir { Stereo mix, stem[NumSections + 1]; };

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

// ---------- Melodía: qué nota está cantando la toma ----------
inline int scaleNote(int degree, int key, bool isMinor)
{
    static const int maj[7] = {0,2,4,5,7,9,11}, mnr[7] = {0,2,3,5,7,8,10};
    const int oct = degree >= 0 ? degree / 7 : -((-degree + 6) / 7);
    return key + 12 * oct + (isMinor ? mnr : maj)[degree - 7 * oct];
}
constexpr int kNoNote = -1000;
// Grado de la escala por cuadro, con histéresis para que el vibrato no cambie de nota.
inline std::vector<int> melodyDegrees(const std::vector<float>& f0, int key, bool isMinor)
{
    std::vector<int> out(f0.size(), kNoNote);
    int held = kNoNote;
    for (size_t i = 0; i < f0.size(); ++i) {
        if (f0[i] <= 0) { held = kNoNote; continue; }
        const double midi = 69 + 12 * std::log2(f0[i] / 440.0);
        int nearest = 0; double bd = 1e9;
        for (int deg = -7; deg < 80; ++deg) {
            const double dist = std::abs(midi - scaleNote(deg, key, isMinor));
            if (dist < bd) { bd = dist; nearest = deg; }
        }
        if (held == kNoNote || std::abs(midi - scaleNote(held, key, isMinor)) > bd + 0.35) held = nearest;
        out[i] = held;
    }
    return out;
}
inline double medianMidi(const std::vector<float>& f0)
{
    std::vector<float> v;
    for (float f : f0) if (f > 0) v.push_back(f);
    if (v.empty()) return 60.0;
    std::nth_element(v.begin(), v.begin() + long(v.size() / 2), v.end());
    return 69 + 12 * std::log2(v[v.size() / 2] / 440.0);
}
inline int octavesTo(double from, double to) { return 12 * int(std::lround((to - from) / 12.0)); }
inline int foldInto(int note, const Range& r)
{
    while (note < r.lo) note += 12;
    while (note > r.hi) note -= 12;
    return note;
}
// Nota que canta una sección cuando la melodía está en "degree".
// Armonía: soprano lleva la melodía; alto y tenor bajan por el acorde; barítono canta la fundamental.
inline int sectionNote(int section, int degree, int key, bool isMinor, bool harmony, double takeMedian)
{
    const Range r = sectionRange(section);
    const int melody = scaleNote(degree, key, isMinor);
    if (!harmony) return foldInto(melody + octavesTo(takeMedian, r.centre), r);
    if (section == Soprano) return foldInto(melody + octavesTo(takeMedian, r.centre), r);
    const int d = ((degree % 7) + 7) % 7;
    static const int majRoot[7] = {0,4,0,3,0,3,4}, minRoot[7] = {0,6,0,3,0,3,6};   // I IV V / i iv VII
    const int root = (isMinor ? minRoot : majRoot)[d];
    if (section == Baritone) {
        const int n = scaleNote(root, key, isMinor);
        return foldInto(n + octavesTo(n, r.centre), r);
    }
    int deg = degree, left = section == Alto ? 1 : 2;
    while (left > 0) {
        --deg;
        const int rel = (((deg - root) % 7) + 7) % 7;
        if (rel == 0 || rel == 2 || rel == 4) --left;
    }
    return foldInto(scaleNote(deg, key, isMinor) + octavesTo(takeMedian, sectionRange(Soprano).centre), r);
}

// Semitonos por cuadro. "gain" vale 0 donde una sección con notas escritas guarda silencio.
inline std::vector<float> sectionShift(int section, const std::vector<float>& f0, const std::vector<int>& degrees,
    const std::vector<Note>& notes, const Settings& st, double hopSec, std::vector<float>& gain)
{
    const size_t n = f0.size();
    std::vector<float> out(n, 0.f);
    gain.assign(n, 1.f);
    const double med = medianMidi(f0);
    float last = 0;
    for (size_t i = 0; i < n; ++i) {
        const double t = double(i) * hopSec;
        const Note* cur = nullptr;
        if (!notes.empty()) {
            const Note* prev = nullptr; const Note* next = nullptr;
            for (const auto& k : notes) {
                if (k.start <= t && (prev == nullptr || k.start >= prev->start)) prev = &k;
                if (k.start > t && (next == nullptr || k.start < next->start)) next = &k;
            }
            // tolera huecos cortos y entradas algo adelantadas; un hueco largo es silencio
            if (prev != nullptr && t <= prev->end + 0.35) cur = prev;
            else if (next != nullptr && next->start - t < 0.35) cur = next;
            else gain[i] = 0.f;
        }
        if (degrees[i] != kNoNote) {
            const int target = cur != nullptr ? cur->pitch
                : sectionNote(section, degrees[i], st.key, st.minorKey, st.harmony, med);
            // Con notas escritas se parte del semitono realmente cantado, no del grado de la escala
            const double sung = cur != nullptr ? std::round(69 + 12 * std::log2(f0[i] / 440.0))
                                               : double(scaleNote(degrees[i], st.key, st.minorKey));
            last = float(target - sung);
        }
        out[i] = last;
    }
    // Quita saltos sueltos (vibrato en el borde de un semitono)
    auto med7 = out;
    for (size_t i = 3; i + 3 < n; ++i) {
        float w[7]; for (int k = 0; k < 7; ++k) w[k] = out[i + size_t(k) - 3];
        std::sort(w, w + 7); med7[i] = w[3];
    }
    return med7;
}

// Reparte notas simultáneas de una sola pista: la más aguda a soprano, la siguiente a alto...
inline void splitChords(std::vector<Note> in, std::vector<Note> (&out)[NumSections])
{
    std::sort(in.begin(), in.end(), [](const Note& a, const Note& b) {
        return std::abs(a.start - b.start) > 0.04 ? a.start < b.start : a.pitch > b.pitch; });
    size_t i = 0;
    while (i < in.size()) {
        size_t j = i;
        while (j < in.size() && in[j].start - in[i].start <= 0.04) ++j;
        std::sort(in.begin() + long(i), in.begin() + long(j), [](const Note& a, const Note& b) { return a.pitch > b.pitch; });
        for (size_t k = i; k < j && k - i < NumSections; ++k) out[k - i].push_back(in[k]);
        i = j;
    }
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

// ---------- Filtros (biquads RBJ) ----------
struct Biquad {
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
    void run(std::vector<float>& x) const {
        double z1 = 0, z2 = 0;
        for (auto& v : x) { const double in = v, y = b0*in + z1; z1 = b1*in - a1*y + z2; z2 = b2*in - a2*y; v = float(y); }
    }
    static Biquad pass(double sr, double hz, bool high) {
        const double w = 2*kPi*std::min(hz, sr*0.45)/sr, c = std::cos(w), al = std::sin(w)/std::sqrt(2.0), a0 = 1 + al;
        Biquad q; const double k = high ? (1 + c) : (1 - c);
        q.b0 = q.b2 = k/2/a0; q.b1 = (high ? -k : k)/a0; q.a1 = -2*c/a0; q.a2 = (1 - al)/a0; return q;
    }
    static Biquad highShelf(double sr, double hz, double db) {
        const double A = std::pow(10, db/40), w = 2*kPi*hz/sr, c = std::cos(w), al = std::sin(w)/std::sqrt(2.0), r = 2*std::sqrt(A)*al;
        const double a0 = (A+1) - (A-1)*c + r; Biquad q;
        q.b0 = A*((A+1) + (A-1)*c + r)/a0; q.b1 = -2*A*((A-1) + (A+1)*c)/a0; q.b2 = A*((A+1) + (A-1)*c - r)/a0;
        q.a1 = 2*((A-1) - (A+1)*c)/a0; q.a2 = ((A+1) - (A-1)*c - r)/a0; return q;
    }
};
inline void filter(Stereo& s, const Biquad& q) { q.run(s.left); q.run(s.right); }

// ---------- Ambiente: distancia y sala ----------
struct RoomShape { float feedback, damping, wet, dryLoss; double preDelay, toneHz; };
inline RoomShape roomShape(int ambience)
{
    if (ambience == Close) return { 0.72f, 0.35f, 1.3f, 0.15f, 0.003, 0 };      // sala corta, voz al frente
    if (ambience == Dark)  return { 0.89f, 0.60f, 1.9f, 0.60f, 0.028, 5200 };   // lejos y con menos agudos
    return { 0.85f, 0.15f, 1.5f, 0.35f, 0.014, 0 };                             // sala abierta y brillante
}
inline void applyRoom(Stereo& s, double sr, float amount, int ambience)
{
    const RoomShape shape = roomShape(ambience);
    if (shape.toneHz > 0) filter(s, Biquad::pass(sr, shape.toneHz, false));
    if (amount <= 0) return;
    const int combs[8] = {1116,1188,1277,1356,1422,1491,1557,1617}, aps[4] = {556,441,341,225};
    const size_t n = s.left.size(), pre = size_t(shape.preDelay * sr);
    std::vector<float> in(n, 0.f);
    for (size_t i = pre; i < n; ++i) in[i] = 0.015f * (s.left[i - pre] + s.right[i - pre]);
    for (int ch = 0; ch < 2; ++ch) {
        std::vector<float> wet(n, 0.f);
        for (int c : combs) {
            std::vector<float> buf(size_t((c + ch*23) * sr / 44100.0), 0.f);
            size_t p = 0; float lp = 0;
            for (size_t i = 0; i < n; ++i) {
                const float o = buf[p]; lp = o * (1.f - shape.damping) + lp * shape.damping;
                buf[p] = in[i] + lp * shape.feedback; wet[i] += o; p = (p + 1) % buf.size();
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
        for (size_t i = 0; i < n; ++i) dst[i] = dst[i] * (1.f - shape.dryLoss*amount) + wet[i] * amount * shape.wet;
    }
}
inline void finish(Stereo& s, double sr, const Settings& st)
{
    applyRoom(s, sr, st.room, st.ambience);
    if (st.brightDb > 0.05f) filter(s, Biquad::highShelf(sr, 6000, st.brightDb));
    if (st.lowCutHz > 20.5f) filter(s, Biquad::pass(sr, st.lowCutHz, true));
}

// ---------- Coro completo ----------
struct Analysis { std::vector<float> f0; std::vector<Mark> marks; std::vector<int> degrees; };
inline Analysis analyse(const std::vector<float>& x, double sr, int hop, const Settings& st)
{
    Analysis a;
    a.f0 = detectPitch(x, sr, hop);
    a.marks = findMarks(x, a.f0, sr, hop);
    a.degrees = melodyDegrees(a.f0, st.key, st.minorKey);
    return a;
}

// "lead" es la toma principal; las secciones con toma propia cantan la suya tal como fue grabada.
inline Choir render(const std::vector<float>& lead, const SectionInput (&sections)[NumSections], double sr,
                     const Settings& st, std::function<bool(float)> progress = {})
{
    Choir choirOut;
    Stereo& mix = choirOut.mix;
    size_t longest = lead.size();
    bool any = !lead.empty();
    for (const auto& s : sections) { longest = std::max(longest, s.take.size()); any |= !s.take.empty(); }
    if (!any || sr <= 0) return choirOut;
    const int hop = std::max(1, int(sr * 0.005));
    Analysis main;
    if (!lead.empty()) main = analyse(lead, sr, hop, st);
    const size_t len = longest + size_t(sr * (st.room > 0 ? 2.5 : 0.1));
    mix.left.assign(len, 0.f); mix.right.assign(len, 0.f);
    auto addToMix = [&](Stereo& t) {
        finish(t, sr, st);
        for (size_t i = 0; i < len; ++i) { mix.left[i] += t.left[i]; mix.right[i] += t.right[i]; }
    };

    std::mt19937 rng(st.seed);
    std::uniform_real_distribution<float> u(-1.f, 1.f);
    const int voices = std::clamp(st.voices, 1, 8);
    static const float centrePan[NumSections] = { -0.45f, 0.45f, -0.15f, 0.15f };
    static const float balance[NumSections] = { 0.9f, 1.f, 1.f, 1.05f };
    for (int s = 0; s < NumSections; ++s) {
        const auto& in = sections[s];
        const bool own = !in.take.empty();
        const auto& x = own ? in.take : lead;
        if (x.empty() || in.level <= 0.001f) continue;
        Stereo& out = choirOut.stem[s];
        out.left.assign(len, 0.f); out.right.assign(len, 0.f);
        Analysis mine;
        if (own) mine = analyse(x, sr, hop, st);
        const Analysis& a = own ? mine : main;

        std::vector<float> gain, shift;
        float formantBase = 1.f;
        if (own && in.notes.empty()) { shift.assign(a.f0.size(), 0.f); gain.assign(a.f0.size(), 1.f); }
        else shift = sectionShift(s, a.f0, a.degrees, in.notes, st, double(hop) / sr, gain);
        if (!own) {
            // Estima si la toma es de voz grave o aguda y acerca el timbre al de la sección
            const float src = float(std::clamp(1.0 + (medianMidi(a.f0) - 52.0) / 15.0 * 0.17, 1.0, 1.17));
            formantBase = sectionRange(s).tract / src;
        }
        for (int v = 0; v < voices; ++v) {
            if (progress && !progress((float(s) + float(v) / float(voices)) / NumSections)) return Choir{};
            const float formant = formantBase * (1.f + 0.05f * u(rng));
            const float detune = u(rng) * (4.f + 13.f * st.humanize);
            const float delay = 0.002f + std::abs(u(rng)) * (0.006f + 0.032f * st.humanize);
            const auto y = renderVoice(x, a.marks, shift, sr, hop, formant, detune, delay, st.humanize,
                                       st.seed * 131u + unsigned(s * 16 + v), len);
            const float spread = voices > 1 ? (float(v) / float(voices - 1) - 0.5f) * 0.9f : 0.f;
            const float pan = std::clamp((centrePan[s] + spread) * st.width, -1.f, 1.f);
            const double ang = (pan + 1.0) * kPi / 4.0;
            const float level = in.level * balance[s] / std::sqrt(float(voices * NumSections));
            const float gl = float(std::cos(ang)) * level, gr = float(std::sin(ang)) * level;
            float env = gain.empty() ? 1.f : gain[0];
            const float k = float(1.0 - std::exp(-1.0 / (0.03 * sr)));
            for (size_t i = 0; i < len; ++i) {
                const size_t f = i / size_t(hop);
                env += k * ((f < gain.size() ? gain[f] : 1.f) - env);
                out.left[i] += y[i] * gl * env; out.right[i] += y[i] * gr * env;
            }
        }
        addToMix(out);
    }
    if (!lead.empty() && st.leadLevel > 0.001f) {
        Stereo& t = choirOut.stem[NumSections];
        t.left.assign(len, 0.f);
        for (size_t i = 0; i < lead.size(); ++i) t.left[i] = lead[i] * st.leadLevel * 0.7f;
        t.right = t.left;
        addToMix(t);
    }
    // Un solo nivel para todo: ni la mezcla ni las pistas saturan, y las pistas siguen sumando la mezcla
    float peak = 0;
    auto each = [&](auto&& fn) { fn(mix); for (auto& t : choirOut.stem) fn(t); };
    each([&](Stereo& t) { for (auto* c : { &t.left, &t.right }) for (float v : *c) peak = std::max(peak, std::abs(v)); });
    if (peak > 1e-6f) each([g = 0.89f / peak](Stereo& t) { for (auto* c : { &t.left, &t.right }) for (float& v : *c) v *= g; });
    if (progress) progress(1.f);
    return choirOut;
}
} // namespace choir
