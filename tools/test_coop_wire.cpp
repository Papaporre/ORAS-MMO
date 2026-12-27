// Test: g++ -std=gnu++11 -Wall -Wextra -I3ds_plugin/Includes tools/test_coop_wire.cpp -o /tmp/t && /tmp/t
#include "CoopWire.hpp"
#include <cstdio>
#include <cstdlib>
using namespace Coop;
#define CHECK(x) do { if (!(x)) { printf("FEHLER Zeile %d: %s\n", __LINE__, #x); exit(1); } } while (0)

int main() {
    CHECK(sizeof(Team) == 784 && sizeof(Ask) == 56 && sizeof(Choice) == 3);
    CHECK(Crc32((const uint8_t *)"123456789", 9) == 0xCBF43926u);
    static Sender s; static Receiver r;
    uint8_t f[FRAG];
    Team t; for (size_t i = 0; i < sizeof(t); i++) ((uint8_t *)&t)[i] = (uint8_t)(i * 7 + 3);
    CHECK(s.Put(B_TEAM, &t));
    CHECK(s.Pending() == 29);
    for (int i = 0; i < 5; i++) CHECK(s.Put(B_TEAM, &t));
    CHECK(s.Pending() == 174 && !s.Put(B_TEAM, &t));            // passt nicht mehr: nichts halb einreihen
    CHECK(s.Pending() == 174);
    Choice c = { 9, 2, 3 }; CHECK(s.Put(B_CHOICE, &c));
    int got = 0;
    while (s.Next(f)) {
        uint8_t k = r.Feed(f);
        if (k == B_TEAM) { CHECK(!memcmp(r.Data(), &t, sizeof(t))); got |= 1; }
        if (k == B_CHOICE) { CHECK(!memcmp(r.Data(), &c, sizeof(c))); got |= 2; }
    }
    CHECK(got == 3);
    // kaputtes Byte, fehlender Teil, Unsinn
    s.Put(B_TEAM, &t); int n = 0; while (s.Next(f)) { if (n++ == 5) f[9] ^= 1; CHECK(r.Feed(f) == B_NONE); }
    s.Put(B_TEAM, &t); n = 0; while (s.Next(f)) { if (n++ == 5) continue; CHECK(r.Feed(f) == B_NONE); }
    s.Put(B_TEAM, &t); bool ok = false; while (s.Next(f)) ok = r.Feed(f) == B_TEAM; CHECK(ok);   // danach geht es wieder
    for (int i = 0; i < 200000; i++) { for (int j = 0; j < FRAG; j++) f[j] = (uint8_t)rand(); r.Feed(f); }

    // Ein ganzer Kampf fuer das Kampfbild passt in die Warteschlange
    FightHead fh; memset(&fh, 1, sizeof(fh)); FightMon fm; for (size_t i = 0; i < sizeof(fm); i++) ((uint8_t *)&fm)[i] = (uint8_t)(i * 3);
    CHECK(s.Put(B_FIGHT, &fh)); for (int i = 0; i < 9; i++) CHECK(s.Put(B_MON, &fm));
    n = 0; while (s.Next(f)) if (r.Feed(f) == B_MON) { n++; CHECK(!memcmp(r.Data(), &fm, sizeof(fm))); }
    CHECK(n == 9);
    // Aufzeichnung: erst weiter, wenn der Satz mit dem eigenen Teilnehmer ganz da ist
    for (int k = 0; k < 100000; k++) {
        uint8_t d[200]; uint32_t len = 0, end = 0; bool hit = false; uint8_t who = (uint8_t)(rand() & 3);
        for (int q = 0; q < 4; q++) {
            if (rand() % 3 == 0) { d[len++] = 0x20; continue; }
            int m = rand() % 15 + 1, cnt = 0; for (int i = 0; i < 4; i++) cnt += m >> i & 1;
            d[len++] = (uint8_t)(0x90 | cnt); bool mine = false;
            for (int i = 0; i < 4; i++) if (m >> i & 1) { int c4 = rand() % 3; d[len++] = (uint8_t)(i << 5 | c4); for (int j = 0; j < c4 * 4; j++) d[len++] = (uint8_t)rand(); mine |= i == who; }
            if (mine && !hit) { hit = true; end = len; }
        }
        uint32_t cut = (uint32_t)rand() % (len + 1);
        CHECK(RecordReady(d, 0, cut, who) == (hit && end <= cut));
    }

    // Auswahl
    Ask a; memset(&a, 0, sizeof(a)); a.id = 7;
    a.move[0] = AskMove{ 33, 10, 35, (uint8_t)(MOVE_OK | TargetMask(0)) };
    a.move[1] = AskMove{ 45, 0, 40, 0 };                        // keine AP
    a.move[2] = AskMove{ 57, 5, 15, MOVE_OK };                  // trifft mehrere: kein Ziel waehlbar
    a.mon[POS_HOST].hp = 50; a.mon[POS_FOE1].hp = 100; a.mon[POS_GUEST].hp = 80; a.mon[POS_FOE2].hp = 100;
    Picker p; p.Start(a);
    CHECK(p.State() == Picker::P_MOVE && p.Move() == 0);
    Choice o;
    CHECK(!p.Press(Picker::RIGHT, o) && p.Move() == 1);
    CHECK(!p.Press(Picker::OK, o) && p.State() == Picker::P_MOVE);   // nicht einsetzbar
    CHECK(!p.Press(Picker::DOWN, o) && p.Move() == 1);               // Platz 4 ist leer
    p.Press(Picker::LEFT, o); p.Press(Picker::DOWN, o); CHECK(p.Move() == 2);
    CHECK(p.Press(Picker::OK, o) && o.id == 7 && o.move == 2 && o.target == NO_TARGET && p.State() == Picker::P_OFF);
    p.Start(a); CHECK(p.Move() == 2); p.Press(Picker::UP, o);
    CHECK(!p.Press(Picker::OK, o) && p.State() == Picker::P_TARGET && p.Target() == POS_FOE1);
    p.Press(Picker::RIGHT, o); CHECK(p.Target() == POS_FOE2);
    p.Press(Picker::RIGHT, o); CHECK(p.Target() == POS_HOST);
    p.Press(Picker::RIGHT, o); CHECK(p.Target() == POS_FOE1);
    p.Press(Picker::LEFT, o); CHECK(p.Target() == POS_HOST);
    p.Press(Picker::BACK, o); CHECK(p.State() == Picker::P_MOVE);
    p.Press(Picker::OK, o); p.Press(Picker::RIGHT, o); CHECK(p.Press(Picker::OK, o) && o.move == 0 && o.target == POS_FOE2);
    a.mon[POS_FOE1].hp = 0; a.mon[POS_HOST].hp = 0; p.Start(a);      // nur noch ein Ziel: ohne Nachfrage
    CHECK(p.Press(Picker::OK, o) && o.target == POS_FOE2);
    a.move[0].flags &= (uint8_t)~MOVE_OK; p.Start(a); CHECK(p.Move() == 2);
    // Wechseln
    p.Start(a); p.Press(Picker::OTHER, o); CHECK(p.State() == Picker::P_MOVE);          // niemand auf der Bank
    a.swap[0] = AskSwap{ { 25, 20, 100 }, 1 }; p.Start(a);
    p.Press(Picker::OTHER, o); CHECK(p.State() == Picker::P_MOVE);                       // darf nicht (festgehalten)
    a.flags = ASK_CAN_SWAP; p.Start(a);
    CHECK(!p.Press(Picker::OTHER, o) && p.State() == Picker::P_SWAP);
    p.Press(Picker::RIGHT, o); CHECK(p.Swap() == 0);                                     // nur einer da
    p.Press(Picker::BACK, o); CHECK(p.State() == Picker::P_MOVE); p.Press(Picker::OTHER, o);
    CHECK(p.Press(Picker::OK, o) && o.move == SWAP + 1 && o.id == 7 && p.State() == Picker::P_OFF);
    a.swap[1] = AskSwap{ { 6, 20, 50 }, 2 }; a.flags = ASK_MUST_SWAP; p.Start(a);
    CHECK(p.State() == Picker::P_SWAP); CHECK(!p.Press(Picker::BACK, o) && p.State() == Picker::P_SWAP);
    p.Press(Picker::DOWN, o); CHECK(p.Swap() == 1); CHECK(p.Press(Picker::OK, o) && o.move == SWAP + 2);
    // Attacke vergessen
    { Forget v; int s = -1; const uint16_t m[4] = { 33, 57, 45, 98 }; v.Start(m);
      v.Press(Picker::RIGHT, s); CHECK(v.Sel() == 1); v.Press(Picker::OK, s); CHECK(v.State() == Forget::F_CHOOSE && v.HmHint());   // Surfer
      v.Press(Picker::DOWN, s); CHECK(v.Sel() == 3 && !v.HmHint()); v.Press(Picker::DOWN, s); CHECK(v.Sel() == 4);
      v.Press(Picker::DOWN, s); CHECK(v.Sel() == 4); v.Press(Picker::LEFT, s); CHECK(v.Sel() == 4); v.Press(Picker::UP, s); CHECK(v.Sel() == 2);
      CHECK(!v.Press(Picker::OK, s) && v.State() == Forget::F_SURE); v.Press(Picker::BACK, s); CHECK(v.State() == Forget::F_CHOOSE && v.Sel() == 2);
      v.Press(Picker::OK, s); CHECK(v.Press(Picker::OK, s) && s == 2 && v.State() == Forget::F_OFF);
      v.Start(m); v.Press(Picker::BACK, s); v.Press(Picker::OK, s); CHECK(v.Press(Picker::OK, s) && s == 4); }
    { Sender q; Receiver r; Beaten b; b.full = 1; for (int i = 0; i < TRAINER_BYTES; i++) b.bits[i] = (uint8_t)(i * 37); CHECK(q.Put(B_BEATEN, &b));
      uint8_t f[FRAG]; int k = B_NONE, n = 0; while (q.Next(f)) { CHECK(f[0] == B_BEATEN); k = r.Feed(f); n++; } CHECK(k == B_BEATEN && n == 5 && !memcmp(r.Data(), &b, sizeof(b))); }
    puts("alles ok");
}
