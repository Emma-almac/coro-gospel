#include "../Source/ChoirEngine.h"
#include <cstdio>
#include <chrono>
using namespace choir;
static int fails = 0;
#define CHECK(c, msg) do { if (c) printf("OK   %s\n", msg); else { printf("FALLA %s\n", msg); ++fails; } } while(0)

static std::vector<float> tone(double hz, double sr, double secs) {
    std::vector<float> x(size_t(sr*secs)); double ph = 0;
    for (auto& s : x) { ph += 2*kPi*hz/sr; s = float(0.3*std::sin(ph)+0.15*std::sin(2*ph)+0.08*std::sin(3*ph)); }
    return x;
}
static double median(std::vector<float> f) {
    std::vector<float> v; for (size_t i = f.size()/5; i < f.size()*4/5; ++i) if (f[i] > 0) v.push_back(f[i]);
    if (v.empty()) return 0; std::sort(v.begin(), v.end()); return v[v.size()/2];
}
int main() {
    const double sr = 44100; const int hop = int(sr*0.005);
    for (double hz : {110.0, 261.63, 440.0, 700.0}) {
        auto m = median(detectPitch(tone(hz, sr, 1), sr, hop));
        printf("     %.2f -> %.2f\n", hz, m);
        CHECK(std::abs(1200*std::log2(m/hz)) < 15, "detecta el tono");
    }
    // En Do mayor: tercera sobre Do = +4, sobre Re = +3; cuarta abajo de Do = -5
    CHECK(harmonyShift({261.63f}, 0, false, 2)[0] == 4, "tercera de Do es mayor");
    CHECK(harmonyShift({293.66f}, 0, false, 2)[0] == 3, "tercera de Re es menor");
    CHECK(harmonyShift({261.63f}, 0, false, -3)[0] == -5, "cuarta abajo de Do");
    CHECK(harmonyShift({220.0f}, 9, true, 2)[0] == 3, "La menor: tercera menor");
    // PSOLA: el tono de salida es el pedido
    auto x = tone(220, sr, 1.5); auto f0 = detectPitch(x, sr, hop); auto mk = findMarks(x, f0, sr, hop);
    for (float semis : {-12.f, -5.f, 0.f, 4.f, 7.f}) {
        std::vector<float> sh(f0.size(), semis);
        auto y = renderVoice(x, mk, sh, sr, hop, 1.0f, 0, 0, 0, 1, x.size());
        const double want = 220*std::pow(2, semis/12.0), got = median(detectPitch(y, sr, hop));
        printf("     %+.0f st: %.2f (esperado %.2f)\n", semis, got, want);
        CHECK(got > 0 && std::abs(1200*std::log2(got/want)) < 25, "transpone correctamente");
    }
    Settings s; s.voices = 24;
    auto longTake = tone(220, 48000, 30);
    auto a = std::chrono::steady_clock::now();
    auto r = render(longTake, 48000, s);
    printf("     30 s con 24 voces: %.1f s\n", std::chrono::duration<double>(std::chrono::steady_clock::now()-a).count());
    float peak = 0; bool finite = true;
    for (size_t i = 0; i < r.left.size(); ++i) { finite &= std::isfinite(r.left[i]) && std::isfinite(r.right[i]); peak = std::max(peak, std::abs(r.left[i])); }
    CHECK(finite && peak > 0.1f && peak <= 0.9f, "render sin NaN ni saturación");
    CHECK(render({}, sr, s).left.empty(), "entrada vacía");
    CHECK(!render(std::vector<float>(1000, 0.f), sr, s).left.empty(), "silencio corto no falla");
    CHECK(render(x, sr, s, [](float){ return false; }).left.empty(), "se puede cancelar");
    printf("fallas: %d\n", fails); return fails;
}
