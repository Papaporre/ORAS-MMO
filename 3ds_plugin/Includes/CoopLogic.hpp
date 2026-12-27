/*
 * CoopLogic.hpp - Koop-Trainerkaempfe, anhalten, fragen, holen (reine Logik, ohne 3DS-Aufrufe)
 *
 * Host:  Ein Trainerkampf wartet, bis der Partner zusagt. B halten bricht das Warten ab (allein kaempfen).
 * Gast:  bekommt die Frage. START = dazukommen, L = noch nicht. Der Host wartet weiter, START geht jederzeit.
 * Nach dem Ja wartet der Host, bis der Gast angekommen ist (hoechstens COME_MS).
 * Trifft der Gast nach der Ankunft auf einen Trainer, kaempft er sofort mit, ohne den Host wieder zu fragen.
 * Kein Zustand darf das Spiel fuer immer anhalten: Verbindung weg, Partner weg oder Kampf weg beendet das Warten.
 * Test auf dem PC: g++ -std=gnu++11 -I3ds_plugin/Includes tools/test_coop_logic.cpp
 */
#pragma once
#include <cstdint>
#include <cstring>

namespace Coop {

enum Send : uint8_t { SEND_NONE = 0, SEND_ASK, SEND_YES, SEND_NO, SEND_END };
struct Out { Send what; uint8_t to; };

class Logic {
public:
    enum Host : uint8_t { H_IDLE, H_WAIT, H_COMING, H_GO };
    enum Guest : uint8_t { G_NONE, G_ASKED, G_LATER };

    // ---- Host. Jeder Aufruf = ein Bild, in dem der Kampf noch nicht begonnen hat. true = weiter anhalten.
    bool Hold(uint8_t partner, uint64_t now, Out &o) {
        o = Out{ SEND_NONE, 0 };
        if (host == H_GO) { host = H_IDLE; return false; }
        if (host == H_IDLE) {
            if (joinedUntil && now < joinedUntil) { joinedUntil = 0; return false; }   // gemeinsamer Kampf
            if (!partner || guest != G_NONE) return false;      // niemand da, oder der Partner wartet selbst auf uns
            host = H_WAIT; to = partner; said = false; lastAsk = 0;
        } else if (partner != to) {                             // Partner nicht mehr da
            host = H_IDLE;
            return false;
        }
        lastHold = now;
        if (host == H_COMING) {
            if (now - comingAt < COME_MS) return true;
            host = H_IDLE;
            return false;
        }
        if (!lastAsk || now - lastAsk >= ASK_MS) { lastAsk = now; o = Out{ SEND_ASK, to }; }
        return true;
    }
    void Resume() { host = H_GO; }                              // im naechsten Bild noch einmal fragen, ob es losgeht
    void Refuse() { if (host == H_WAIT) host = H_GO; }          // geht nicht gemeinsam: allein los
    bool GiveUp(Out &o) {                                       // B gehalten
        o = Out{ SEND_NONE, 0 };
        if (host != H_WAIT && host != H_COMING) return false;
        host = H_GO;
        o = Out{ SEND_END, to };
        return true;
    }

    // ---- Gast
    bool Answer(bool yes, Out &o) {
        o = Out{ SEND_NONE, 0 };
        if (guest == G_NONE || (!yes && guest == G_LATER)) return false;
        o = Out{ yes ? SEND_YES : SEND_NO, from };
        guest = yes ? G_NONE : G_LATER;
        if (yes) { doneFrom = from; doneAt = lastSeen; }
        return true;
    }

    // ---- Pakete. Rueckgabe: true, wenn sich fuer den Spieler etwas geaendert hat
    bool OnAsk(uint8_t id, uint64_t now) {
        if (host == H_WAIT && id == to) { host = H_GO; return true; }   // beide warten aufeinander: beide los
        if (guest != G_NONE && id != from) return false;                // schon jemand anderes
        if (guest == G_NONE && id == doneFrom && now - doneAt < 3 * ASK_MS) return false;   // Nachzuegler nach der Zusage
        bool fresh = guest == G_NONE;
        if (fresh) { guest = G_ASKED; from = id; }
        lastSeen = now;
        return fresh;
    }
    bool OnYes(uint8_t id, uint64_t now) { if (host != H_WAIT || id != to) return false; host = H_COMING; comingAt = now; return true; }
    bool OnHere(uint8_t id) { if ((host != H_WAIT && host != H_COMING) || id != to) return false; host = H_GO; return true; }
    void Arrived(uint64_t now) { joinedUntil = now + JOINED_MS; }           // Gast ist beim Host
    bool OnNo(uint8_t id)  { if (host != H_WAIT || id != to) return false; said = true; return true; }
    bool OnEnd(uint8_t id) { if (guest == G_NONE || id != from) return false; guest = G_NONE; return true; }
    void OnLeave(uint8_t id) {
        if (guest != G_NONE && id == from) guest = G_NONE;
        if ((host == H_WAIT || host == H_COMING) && id == to) host = H_GO;
        if (id == doneFrom) doneFrom = 0;
    }
    void OnLost() { guest = G_NONE; doneFrom = 0; joinedUntil = 0; if (host == H_WAIT || host == H_COMING) host = H_GO; }

    void Tick(uint64_t now) {
        if (guest != G_NONE && now > lastSeen && now - lastSeen > EXPIRE_MS) guest = G_NONE;
        // Kampf verschwunden, ohne dass er begann (Neustart des Spiels): nichts haengen lassen
        if (host != H_IDLE && now > lastHold && now - lastHold > EXPIRE_MS) host = H_IDLE;
    }

    Host    HostState() const { return host; }
    Guest   GuestState() const { return guest; }
    uint8_t Partner() const { return to; }
    uint8_t From() const { return from; }
    bool    SaidNo() const { return said; }

private:
    static const uint64_t ASK_MS = 1500, EXPIRE_MS = 6000, COME_MS = 25000, JOINED_MS = 60000;
    Host     host = H_IDLE;
    Guest    guest = G_NONE;
    uint8_t  to = 0, from = 0, doneFrom = 0;
    bool     said = false;
    uint64_t lastAsk = 0, lastHold = 0, lastSeen = 0, doneAt = 0, comingAt = 0, joinedUntil = 0;
};

} // namespace Coop
