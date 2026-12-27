/*
 * CoopShare.hpp - besiegte Trainer teilen (reine Logik, ohne 3DS-Aufrufe)
 *
 * Der Host schickt alle Trainer, die bei ihm besiegt sind. Der Mitspieler schickt nur, wen er in dieser Sitzung selbst neu
 * besiegt hat: sonst uebernaehme der Host den ganzen Vorsprung eines aelteren Spielstands. Es wird nie etwas zurueckgenommen.
 * Eingetragen wird erst, wenn der Trainer als normaler Trainer auf der Karte steht (GameHook/Coop.cpp). Arenaleiter und
 * Kaempfe der Handlung bleiben so aussen vor; "besiegt" ohne den Rest ihrer Szene koennte das Spiel blockieren.
 * Arenaleiter: siehe CoopStory.hpp.
 * Test auf dem PC: g++ -std=gnu++11 -I3ds_plugin/Includes tools/test_coop_share.cpp
 */
#pragma once
#include <cstdint>
#include <cstring>

namespace Coop {

static const int TRAINERS = 0x3D4, TRAINER_BYTES = (TRAINERS + 7) / 8;

#pragma pack(push, 1)
struct Beaten { uint8_t full, badges; uint8_t bits[TRAINER_BYTES]; };   // badges: eigene Orden, dazu CoopStory.hpp
#pragma pack(pop)

// Skript-Nummer einer Figur -> Trainer. 3000 + n, der zweite eines Paares 5000 + n. -1 = keiner
inline int TrainerOf(uint16_t script) {
    int n = script >= 5000 ? script - 5000 : script - 3000;
    return n >= 0 && n < TRAINERS ? n : -1;
}

class TrainerShare {
public:
    // Eigener Stand, waehrend der Spieler auf der Karte ist. true = das, was zu schicken ist, hat sich geaendert
    bool Own(const uint8_t now[TRAINER_BYTES]) {
        if (known && !memcmp(now, last, TRAINER_BYTES)) return false;
        int lost = 0, gained = 0;
        for (int i = 0; known && i < TRAINER_BYTES; i++) {
            lost += Bits(last[i] & ~now[i]);
            gained += Bits(now[i] & ~last[i] & ~got[i]);
        }
        if (known && !lost && gained <= GAIN_MAX) {
            for (int i = 0; i < TRAINER_BYTES; i++) won[i] |= now[i] & ~last[i] & ~got[i];
        }                                                   // sonst wurde ein anderer Spielstand geladen: kein eigener Sieg
        memcpy(last, now, TRAINER_BYTES);
        known = true;
        return true;
    }
    void Make(bool host, Beaten &b) const { b.full = host; b.badges = 0; memcpy(b.bits, host ? last : won, TRAINER_BYTES); }
    // Rueckgabe: wie viele fuer mich neu sind
    int Take(const Beaten &b) {
        int n = 0;
        for (int i = 0; i < TRAINER_BYTES; i++) {
            uint8_t b2 = i == TRAINER_BYTES - 1 && TRAINERS % 8 ? b.bits[i] & ((1 << TRAINERS % 8) - 1) : b.bits[i];
            n += Bits(b2 & ~got[i] & ~last[i]);
            got[i] |= b2;
            any |= got[i] != 0;
        }
        return n;
    }
    bool Known() const { return known; }
    bool Any() const { return any; }
    bool Shared(int t) const { return t >= 0 && t < TRAINERS && (got[t >> 3] >> (t & 7) & 1); }
private:
    static const int GAIN_MAX = 4;                          // mehr auf einmal besiegt niemand
    static int Bits(int x) { int n = 0; for (x &= 0xFF; x; x &= x - 1) n++; return n; }
    uint8_t last[TRAINER_BYTES] = {}, won[TRAINER_BYTES] = {}, got[TRAINER_BYTES] = {};
    bool known = false, any = false;
};

} // namespace Coop
