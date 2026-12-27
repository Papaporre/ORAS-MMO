// g++ -std=gnu++11 -Wall -Wextra -I3ds_plugin/Includes tools/test_coop_logic.cpp -o /tmp/t && /tmp/t
#include "CoopLogic.hpp"
#include <cstdio>
#include <cstdlib>
using namespace Coop;
#define CHECK(x) do { if (!(x)) { printf("FEHLER Zeile %d: %s\n", __LINE__, #x); exit(1); } } while (0)
int main() {
    Out o;
    { Logic h; CHECK(!h.Hold(0, 1, o)); CHECK(h.HostState() == Logic::H_IDLE); }                 // allein: sofort
    {   // ja
        Logic h, g; uint64_t t = 1000;
        CHECK(h.Hold(2, t, o) && o.what == SEND_ASK && o.to == 2);
        CHECK(h.Hold(2, t + 33, o) && o.what == SEND_NONE);
        CHECK(h.Hold(2, t + 1500, o) && o.what == SEND_ASK);
        CHECK(g.OnAsk(1, t)); CHECK(!g.OnAsk(1, t + 1500));
        CHECK(g.Answer(true, o) && o.what == SEND_YES && o.to == 1);
        CHECK(!g.OnAsk(1, t + 1600) && g.GuestState() == Logic::G_NONE);                          // Nachzuegler
        CHECK(h.OnYes(2, t + 1650)); CHECK(h.Hold(2, t + 1700, o) && o.what == SEND_NONE);        // wartet auf die Ankunft
        CHECK(!h.OnHere(3)); CHECK(h.OnHere(2)); CHECK(!h.Hold(2, t + 5000, o)); CHECK(h.HostState() == Logic::H_IDLE);
        CHECK(h.Hold(2, t + 60000, o)); CHECK(g.OnAsk(1, t + 60000));                             // naechster Kampf
    }
    {   // nein, spaeter doch
        Logic h, g; h.Hold(2, 1, o); g.OnAsk(1, 1);
        CHECK(g.Answer(false, o) && o.what == SEND_NO); CHECK(!g.Answer(false, o));
        CHECK(h.OnNo(2) && h.SaidNo() && h.Hold(2, 40, o));
        CHECK(g.Answer(true, o) && o.what == SEND_YES); CHECK(h.OnYes(2, 60)); CHECK(h.Hold(2, 80, o));
        CHECK(!h.Hold(2, 60 + 25000, o)); CHECK(h.HostState() == Logic::H_IDLE);                  // kommt nie an: weiter
    }
    { Logic h; h.Hold(2, 1, o); CHECK(h.GiveUp(o) && o.what == SEND_END); CHECK(!h.Hold(2, 40, o)); }   // B
    { Logic h; h.Hold(2, 1, o); CHECK(!h.Hold(0, 40, o)); CHECK(h.HostState() == Logic::H_IDLE); }      // Partner weg
    { Logic h; h.Hold(2, 1, o); h.OnLost(); CHECK(!h.Hold(0, 40, o)); }
    { Logic h; h.Hold(2, 1, o); h.OnLeave(2); CHECK(!h.Hold(3, 40, o)); }
    { Logic h; h.Hold(2, 1, o); CHECK(!h.OnYes(3, 2)); CHECK(h.Hold(2, 40, o)); }                          // Fremder
    {   // beide gleichzeitig
        Logic a, b; a.Hold(2, 1, o); b.Hold(1, 1, o);
        CHECK(a.OnAsk(2, 5)); CHECK(b.OnAsk(1, 5)); CHECK(!a.Hold(2, 9, o)); CHECK(!b.Hold(1, 9, o));
    }
    { Logic g; g.OnAsk(1, 1000); CHECK(!g.Hold(1, 1100, o)); }          // Gast geht selbst in einen Kampf: nicht festhaengen
    { Logic g; g.OnAsk(1, 1000); g.Tick(6900); CHECK(g.GuestState() == Logic::G_ASKED); g.Tick(7100); CHECK(g.GuestState() == Logic::G_NONE); }
    { Logic h; h.Hold(2, 1000, o); h.OnYes(2, 1100); h.Tick(9000); CHECK(h.HostState() == Logic::H_IDLE); CHECK(h.Hold(2, 9100, o)); }
    { Logic g; g.OnAsk(1, 1); CHECK(g.OnEnd(1)); CHECK(!g.OnEnd(1)); }
    {   // unterwegs: B, Verbindung weg, Partner weg
        Logic a, b, c; Logic *l[3] = { &a, &b, &c };
        for (Logic *x : l) { x->Hold(2, 1, o); x->OnYes(2, 2); }
        CHECK(a.GiveUp(o) && o.what == SEND_END && !a.Hold(2, 40, o)); b.OnLost(); CHECK(!b.Hold(0, 40, o)); c.OnLeave(2); CHECK(!c.Hold(0, 40, o));
    }
    {   // Gast angekommen: sein naechster Trainerkampf laeuft sofort, der danach fragt wieder
        Logic g; g.OnAsk(1, 1000); g.Answer(true, o); g.Arrived(5000);
        CHECK(!g.Hold(1, 6000, o)); CHECK(g.Hold(1, 90000, o));
        Logic k; k.Arrived(5000); CHECK(k.Hold(1, 5000 + 60001, o));                              // zu spaet: normaler Kampf
    }
    { Logic l; Out o; CHECK(l.Hold(2, 1000, o)); l.Refuse(); CHECK(!l.Hold(2, 1016, o)); l.Refuse(); CHECK(l.HostState() == Logic::H_IDLE); }   // verschiedene Bauten
    puts("alle Tests ok");
}
