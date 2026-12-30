#include "../Source/ChoirEngine.h"
#include <cstdio>
#include <chrono>
using namespace choir;
static int fails = 0;
#define CHECK(c, msg) do { if (c) printf("OK    %s\n", msg); else { printf("FALLA %s\n", msg); ++fails; } } while(0)
static const double sr = 44100;
static const int hop = int(sr * 0.005);

// Voz sintética: tren de armónicos con formantes fijos, vibrato y respiraciones
static std::vector<float> sing(const std::vector<int>& notes, double each) {
    std::vector<float> x; double ph = 0;
    for (int m : notes) {
        const size_t n = size_t(sr * each);
        for (size_t i = 0; i < n; ++i) {
            const double t = double(i) / sr, hz = 440 * std::pow(2, (m - 69 + 0.25 * std::sin(2*kPi*5.2*t)) / 12.0);
            ph += 2 * kPi * hz / sr;
            double s = 0;
            for (int h = 1; h * hz < 5000; ++h) {
                const double f = h * hz;
                const double a = std::exp(-std::pow((f-700)/250,2)) + 0.6*std::exp(-std::pow((f-1200)/300,2)) + 0.25*std::exp(-std::pow((f-2700)/500,2)) + 0.05;
                s += a / h * std::sin(h * ph);
            }
            const double env = std::min(1.0, std::min(t, each - t) / 0.03);
            x.push_back(float(0.25 * s * env));
        }
    }
    return x;
}
static double med(const std::vector<float>& f, size_t a, size_t b) {
    std::vector<float> v;
    for (size_t i = a; i < b && i < f.size(); ++i) if (f[i] > 0) v.push_back(f[i]);
    if (v.empty()) return 0;
    std::sort(v.begin(), v.end());
    return 69 + 12 * std::log2(v[v.size()/2] / 440.0);
}
static float rms(const std::vector<float>& x, double a, double b) {
    double e = 0; size_t i0 = size_t(a*sr), i1 = std::min(x.size(), size_t(b*sr));
    for (size_t i = i0; i < i1; ++i) e += double(x[i]) * x[i];
    return float(std::sqrt(e / double(i1 - i0)));
}
static Settings dry() { Settings s; s.room = 0; s.humanize = 0; s.voices = 1; s.width = 0; return s; }

int main() {
    // Acordes en Do mayor con la melodía en Do5
    const double m = 72;
    CHECK(sectionNote(Soprano, 42, 0, false, true, m) == 72, "soprano lleva la melodia (Do5)");
    CHECK(sectionNote(Alto,    42, 0, false, true, m) == 67, "alto canta Sol4");
    CHECK(sectionNote(Tenor,   42, 0, false, true, m) == 64, "tenor canta Mi4");
    CHECK(sectionNote(Baritone,42, 0, false, true, m) % 12 == 0, "baritono canta la fundamental");
    bool ranges = true, inChord = true;
    for (int minor = 0; minor < 2; ++minor) for (int key = 0; key < 12; ++key)
        for (double md : {45.0, 52.0, 60.0, 67.0, 74.0}) for (int d = 21; d < 49; ++d)
            for (int s = 0; s < NumSections; ++s) {
                const int n = sectionNote(s, d, key, minor, true, md); const Range r = sectionRange(s);
                ranges &= n >= r.lo && n <= r.hi;
                bool inScale = false;
                for (int g = 0; g < 7; ++g) inScale |= ((n - scaleNote(g, key, minor)) % 12 + 12) % 12 == 0;
                inChord &= inScale;
            }
    CHECK(ranges, "ninguna seccion sale de su registro (12 tonos, mayor y menor)");
    CHECK(inChord, "todas las notas quedan en la escala");

    // Toma masculina: cada sección suena en su nota y registro
    const std::vector<int> tune = {48, 52, 55, 53};           // Do3 Mi3 Sol3 Fa3
    const auto take = sing(tune, 0.6);
    for (int s = 0; s < NumSections; ++s) {
        SectionInput in[NumSections]; for (auto& q : in) q.level = 0; in[s].level = 1;
        const auto r = render(take, in, sr, dry());
        const auto f = detectPitch(r.left, sr, hop);
        const auto deg = melodyDegrees(detectPitch(take, sr, hop), 0, false);
        const double mm = medianMidi(detectPitch(take, sr, hop));
        bool ok = true;
        for (size_t k = 0; k < tune.size(); ++k) {
            const double got = med(f, 120*k + 30, 120*k + 100);
            const int want = sectionNote(s, deg[120*k + 60], 0, false, true, mm);
            printf("      seccion %d nota %zu: %.2f (esperado %d)\n", s, k, got, want);
            ok &= std::abs(got - want) < 0.35;
        }
        CHECK(ok, "la seccion canta la nota de su acorde");
    }
    // MIDI: manda la nota escrita, y un hueco largo calla la sección
    {
        SectionInput in[NumSections]; for (auto& q : in) q.level = 0;
        in[Alto].level = 1; in[Alto].notes = { {0.0, 0.58, 61}, {1.8, 2.4, 63} };
        const auto r = render(take, in, sr, dry());
        const auto f = detectPitch(r.left, sr, hop);
        const double a = med(f, 30, 100), b = med(f, 390, 460);
        printf("      MIDI: %.2f (61) y %.2f (63)\n", a, b);
        CHECK(std::abs(a - 61) < 0.35 && std::abs(b - 63) < 0.35, "respeta notas MIDI fuera de la escala");
        CHECK(rms(r.left, 1.1, 1.35) < 0.02f * rms(r.left, 0.1, 0.5), "calla en un silencio escrito");
    }
    // Toma propia: conserva su melodía aunque no haya toma principal
    {
        SectionInput in[NumSections]; in[Tenor].take = sing({57}, 1.0);
        const auto r = render({}, in, sr, dry());
        const double got = med(detectPitch(r.left, sr, hop), 40, 160);
        CHECK(std::abs(got - 57) < 0.35, "toma propia suena como fue cantada");
    }
    {
        std::vector<Note> o[NumSections];
        splitChords({ {0,1,60}, {0.01,1,72}, {0,1,67}, {0.02,1,48}, {1,2,71}, {1,2,62} }, o);
        CHECK(o[0].size()==2 && o[0][0].pitch==72 && o[1][0].pitch==67 && o[2][0].pitch==60 && o[3][0].pitch==48
              && o[0][1].pitch==71 && o[1][1].pitch==62, "reparte acordes de agudo a grave");
    }
    {
        SectionInput in[NumSections]; Settings st; st.voices = 8;
        std::vector<float> lng; for (int i = 0; i < 12; ++i) lng.insert(lng.end(), take.begin(), take.end());
        const auto t0 = std::chrono::steady_clock::now();
        const auto r = render(lng, in, sr, st);
        printf("      %.0f s de toma, 32 voces: %.1f s\n", double(lng.size())/sr, std::chrono::duration<double>(std::chrono::steady_clock::now()-t0).count());
        float peak = 0; bool fin = true;
        for (size_t i = 0; i < r.left.size(); ++i) { fin &= std::isfinite(r.left[i]) && std::isfinite(r.right[i]); peak = std::max({peak, std::abs(r.left[i]), std::abs(r.right[i])}); }
        CHECK(fin && peak > 0.1f && peak < 0.9f, "32 voces sin NaN ni saturacion");
        CHECK(render({}, in, sr, st).left.empty(), "sin tomas no hace nada");
        CHECK(!render(std::vector<float>(1000, 0.f), in, sr, st).left.empty(), "silencio corto no falla");
        CHECK(render(take, in, sr, st, [](float) { return false; }).left.empty(), "se puede cancelar");
    }
    printf("fallas: %d\n", fails);
    return fails;
}
