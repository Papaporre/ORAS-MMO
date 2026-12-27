#include "CoopShare.hpp"
#include <cstdio>
#include <cstdlib>
#define CHECK(x) do { if (!(x)) { printf("FEHLER Zeile %d: %s\n", __LINE__, #x); exit(1); } } while (0)
using namespace Coop;
struct S { uint8_t b[TRAINER_BYTES]; S() { memset(b, 0, sizeof(b)); } S &on(int t) { b[t >> 3] |= 1 << (t & 7); return *this; } };
static bool has(const Beaten &b, int t) { return b.bits[t >> 3] >> (t & 7) & 1; }
int main() {
    CHECK(TRAINER_BYTES == 123 && sizeof(Beaten) == 124);
    CHECK(TrainerOf(2999) == -1 && TrainerOf(3000) == 0 && TrainerOf(3979) == 979 && TrainerOf(3980) == -1 && TrainerOf(5000) == 0 && TrainerOf(5979) == 979 && TrainerOf(5980) == -1 && TrainerOf(0xFFFF) == -1);
    TrainerShare host, gast; Beaten m;
    S h; h.on(5).on(300); S g; for (int i = 600; i < 700; i++) g.on(i);   // Gast hat eigenen Vorsprung
    CHECK(!host.Known() && host.Own(h.b) && !host.Own(h.b) && gast.Own(g.b));
    host.Make(true, m); CHECK(has(m, 5) && has(m, 300) && !has(m, 600)); CHECK(gast.Take(m) == 2 && gast.Take(m) == 0);
    CHECK(gast.Shared(5) && gast.Shared(300) && !gast.Shared(6) && !gast.Shared(-1) && !gast.Shared(980) && gast.Any());
    gast.Make(false, m); for (int i = 0; i < TRAINERS; i++) CHECK(!has(m, i));   // Vorsprung geht nicht an den Host
    g.on(5); CHECK(gast.Own(g.b)); gast.Make(false, m); CHECK(!has(m, 5));       // uebernommen ist kein eigener Sieg
    g.on(42); gast.Own(g.b); gast.Make(false, m); CHECK(has(m, 42) && !has(m, 600)); CHECK(host.Take(m) == 1 && host.Shared(42));
    h.on(42); host.Own(h.b); host.Make(true, m); CHECK(has(m, 42));
    // anderer Spielstand geladen
    S n; for (int i = 100; i < 200; i++) n.on(i); gast.Own(n.b); gast.Make(false, m); CHECK(has(m, 42) && !has(m, 150));
    for (int i = 200; i < 210; i++) n.on(i);
    gast.Own(n.b); gast.Make(false, m); CHECK(!has(m, 205));
    memset(&m, 0xFF, sizeof(m)); CHECK(host.Take(m) > 0); CHECK(host.Shared(979) && !host.Shared(980));
    puts("alles ok");
}
