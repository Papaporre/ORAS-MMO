#include "CoopWire.hpp"
#include <cstdio>
#include <cstdlib>
#define CHECK(x) do { if (!(x)) { printf("FEHLER Zeile %d: %s\n", __LINE__, #x); exit(1); } } while (0)
using namespace Coop;
static void flag(Shot &s, int f, bool on) { if (on) s.flags[f >> 3] |= 1 << (f & 7); else s.flags[f >> 3] &= ~(1 << (f & 7)); }
static uint16_t &work(Shot &s, int w) { return s.works[w - SW_BASE]; }
static Shot start() {
    static Shot s; memset(&s, 0, sizeof(s));
    s.badges = 1; work(s, 0x4050) = 3; work(s, 0x4100) = 7; flag(s, 0x200, true);
    s.bag[0][0] = 17; s.bag[0][1] = 5; s.bag[300][0] = 366; s.bag[300][1] = 1;   // 5 Traenke, eine TM
    return s;
}
// Was ein Arenaleiter tut
static void gym(Shot &s) {
    s.badges |= 2; flag(s, 0x6CC + 563, true); flag(s, 0x6CC + 40, true); flag(s, 0xAD0, true); flag(s, 0x200, false);
    work(s, 0x4050) = 4; s.bag[301][0] = 335; s.bag[301][1] = 1; s.team[1][0] = 258; s.team[1][1] = 280;
}
static void noise(Shot &s) {                                // aendert sich nebenbei, geht niemanden etwas an
    flag(s, 3, true); flag(s, 0x460, true); flag(s, 0xC31, true); flag(s, 0xAA4, true); work(s, 0x4002) = 9; work(s, 0x4021) = 233; work(s, 0x4056) = 1;
    s.bag[0][1] = 3;
}
int main() {
    printf("Sieg %d Bytes, %d Teile\n", (int)sizeof(StoryWin), Parts(sizeof(StoryWin)));
    CHECK(Parts(sizeof(StoryWin)) < 60 && sizeof(StoryWin) <= (size_t)BLOB_MAX && BlobSize(B_STORYACK) == 6 && BlobSize(B_STORY) == (int)sizeof(StoryWin));
    Shot a = start(), b = a; gym(b); noise(b);
    static StoryWin w; int o; uint16_t which[SM_OTHERS];
    CHECK(MakeWin(a, b, false, 77, w) == DIFF_OK);
    CHECK(w.before == 1 && w.after == 3 && w.nFlags == 4 && w.nWorks == 1 && w.nItems == 1 && w.gym == 1 && w.item[0].id == 335 && w.item[0].count == 1);
    for (int i = 0; i < w.nFlags; i++) CHECK(!OwnFlag(w.flags[i] & 0x7FFF));
    // gleicher Stand -> passt; Rauschen beim Mitspieler stoert nicht
    Shot g = a; noise(g); flag(g, 0x500, true); flag(g, 0x6CC + 40, true);
    CHECK(JudgeWin(w, g, o, which) == V_OK && o == 0);
    // schon da / andere Orden (hinterher und voraus)
    Shot x = g; x.badges = 3; CHECK(JudgeWin(w, x, o, which) == V_ALREADY);
    x = g; x.badges = 0; CHECK(JudgeWin(w, x, o, which) == V_BADGES);
    x = g; x.badges = 5; CHECK(JudgeWin(w, x, o, which) == V_BADGES);
    // Wert passt nicht: weder vorher noch nachher
    x = g; work(x, 0x4050) = 2; CHECK(JudgeWin(w, x, o, which) == V_CLASH && o == 1 && which[0] == 0x4050);
    x = g; work(x, 0x4050) = 4; CHECK(JudgeWin(w, x, o, which) == V_OK);
    // andere Stelle der Handlung verschieden -> fragen
    x = g; work(x, 0x4100) = 6; work(x, 0x4101) = 1; CHECK(JudgeWin(w, x, o, which) == V_ASK && o == 2 && which[0] == 0x4100 && which[1] == 0x4101);
    x = g; for (int i = 0x4030; i < 0x4178; i++) if (i != 0x4050) work(x, i) = 999; CHECK(JudgeWin(w, x, o, which) == V_ASK && o > 300);
    // TM: nur wenn sie fehlt
    CHECK(ItemsFor(w.item[0], g) == 1); x = g; x.bag[5][0] = 335; x.bag[5][1] = 1; CHECK(ItemsFor(w.item[0], x) == 0);
    StoryItem trank = { 17, 2 }; CHECK(ItemsFor(trank, x) == 2);
    // Probe
    b = a; noise(b); flag(b, 0x6CC + 10, true);
    CHECK(MakeWin(a, b, true, 1, w) == DIFF_OK && w.nFlags == 1 && !w.nWorks && !w.nItems && w.gym == 0xFF && w.probe && JudgeWin(w, g, o, which) == V_OK);
    CHECK(MakeWin(a, b, false, 1, w) == DIFF_BADGE);
    // Unsinn: zwei Orden auf einmal, Orden weg, anderer Spielstand, kaputte Nachricht
    b = a; b.badges = 7; CHECK(MakeWin(a, b, false, 1, w) == DIFF_BADGE);
    b = a; b.badges = 2; CHECK(MakeWin(a, b, false, 1, w) == DIFF_BADGE);
    b = a; gym(b); for (int f = 0x100; f < 0x150; f++) flag(b, f, true); CHECK(MakeWin(a, b, false, 1, w) == DIFF_MANY);
    b = a; gym(b); for (int k = 0x4060; k < 0x4090; k++) work(b, k) = 5; CHECK(MakeWin(a, b, false, 1, w) == DIFF_MANY);
    b = a; gym(b); CHECK(MakeWin(a, b, false, 1, w) == DIFF_OK);
    StoryWin k = w; k.nFlags = 200; CHECK(JudgeWin(k, g, o, which) == V_BAD);
    k = w; k.flags[0] = 0x7000; CHECK(JudgeWin(k, g, o, which) == V_BAD);
    k = w; k.flags[0] = 3; CHECK(JudgeWin(k, g, o, which) == V_BAD);
    k = w; k.work[0].id = 0x4200; CHECK(JudgeWin(k, g, o, which) == V_BAD);
    k = w; k.work[0].before = 9; CHECK(JudgeWin(k, g, o, which) == V_BAD);
    k = w; k.after = k.before; CHECK(JudgeWin(k, g, o, which) == V_BAD);
    k = w; k.gym = 8; CHECK(JudgeWin(k, g, o, which) == V_BAD);
    srand(5);
    for (int n = 0; n < 300000; n++) {                      // zufaellig kaputt: nie ausserhalb der Grenzen
        k = w; for (int i = 0; i < 4; i++) ((uint8_t *)&k)[rand() % (n & 1 ? 300 : sizeof(k))] = rand();
        Verdict v = JudgeWin(k, g, o, which); CHECK(v != V_NONE);
        if (v == V_OK || v == V_ASK) {
            CHECK(k.nFlags <= SM_FLAGS && k.nWorks <= SM_WORKS && k.nItems <= SM_ITEMS);
            for (int i = 0; i < k.nFlags; i++) CHECK((k.flags[i] & 0x7FFF) < SF_COUNT);
            for (int i = 0; i < k.nWorks; i++) CHECK(k.work[i].id >= SW_BASE && k.work[i].id < SW_BASE + SW_COUNT);
        }
    }
    // Uebertragung in Teilen
    static Sender s; static Receiver r; uint8_t f[FRAG], got = 0;
    CHECK(s.Put(B_STORY, &w)); while (s.Next(f)) { uint8_t q = r.Feed(f); if (q) got = q; }
    CHECK(got == B_STORY && !memcmp(r.Data(), &w, sizeof(w)));
    // Wann ist die Szene vorbei
    StoryWatch t; CHECK(t.Step(true, true, 5) == StoryWatch::W_WAIT);
    t.Begin(); CHECK(t.Step(false, false, 100) == StoryWatch::W_WAIT && t.Step(true, false, 200) == StoryWatch::W_WAIT && t.Step(false, true, 900) == StoryWatch::W_WAIT);
    CHECK(t.Step(true, true, 1000) == StoryWatch::W_WAIT && t.Step(true, true, 1999) == StoryWatch::W_WAIT && t.Step(true, true, 2000) == StoryWatch::W_WIN && !t.On());
    t.Begin(); t.Step(true, false, 1000); CHECK(t.Step(true, false, 3999) == StoryWatch::W_WAIT && t.Step(true, false, 4000) == StoryWatch::W_PROBE);
    puts("alles ok");
}
