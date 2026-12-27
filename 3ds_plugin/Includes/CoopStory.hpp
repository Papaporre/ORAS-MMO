/*
 * CoopStory.hpp - Arenasieg auch fuer den Mitspieler (reine Logik, ohne 3DS-Aufrufe)
 *
 * Was ein Arenaleiter am Spielstand aendert, steht in seinem Skript: Schalter, Werte der Handlung, Orden, TM, Eintrag des
 * Siegerteams. Statt das je Arena nachzubauen, merkt sich der Host den Stand vor dem Kampf und schickt danach den Unterschied.
 * Der Mitspieler uebernimmt ihn ganz oder gar nicht:
 *   - gleiche Orden wie der Host vorher, und jeder geaenderte Wert steht bei ihm so wie beim Host (vorher oder schon nachher)
 *   - stehen andere Werte der Handlung verschieden, wird er gefragt
 * Nach normalen Trainerkaempfen laeuft derselbe Weg als Probe mit (ohne einzutragen): so zeigt schon das normale Spielen im
 * Protokoll, ob er stimmt.
 * Test auf dem PC: g++ -std=gnu++11 -I3ds_plugin/Includes tools/test_coop_story.cpp
 */
#pragma once
#include <cstdint>
#include <cstring>

namespace Coop {

static const int SF_BYTES = 0x1A0, SF_COUNT = 0xD00;        // Schalter der Ereignisse
static const int SW_BASE = 0x4000, SW_COUNT = 0x178;        // Werte der Handlung
static const int BAG_SLOTS = 0xB90 / 4, GYMS = 8;
static const int SM_FLAGS = 64, SM_WORKS = 32, SM_ITEMS = 8, SM_OTHERS = 12;

struct Shot {                                               // alles, was ein Arenasieg beruehren kann
    uint8_t  flags[SF_BYTES];
    uint16_t works[SW_COUNT];
    uint32_t badges;
    uint16_t bag[BAG_SLOTS][2];                             // Item, Anzahl
    uint16_t team[GYMS][6];                                 // Siegerteam je Arena
    bool Flag(int f) const { return flags[f >> 3] >> (f & 7) & 1; }
    int  Has(uint16_t item) const { for (int i = 0; i < BAG_SLOTS; i++) if (bag[i][0] == item) return bag[i][1]; return 0; }
};

#pragma pack(push, 1)
struct StoryWork { uint16_t id, before, after; };
struct StoryItem { uint16_t id, count; };
struct StoryWin {                                           // Host -> Mitspieler
    uint32_t id;                                            // je Sieg eine neue Nummer
    uint8_t  probe, before, after, gym;                     // before/after: Orden; gym: Eintrag des Siegerteams, 0xFF = keiner
    uint8_t  nFlags, nWorks, nItems, again;                 // again: hatte ihn schon und hat ohne Speichern neu geladen -> immer fragen
    uint16_t flags[SM_FLAGS];                               // Bit 15 = jetzt an
    StoryWork work[SM_WORKS];
    StoryItem item[SM_ITEMS];
    uint16_t was[SW_COUNT];                                 // alle Werte des Hosts vor dem Kampf
};
struct StoryAck { uint32_t id; uint8_t verdict, others; };  // Mitspieler -> Host
#pragma pack(pop)

// Nicht vergleichen und nicht uebertragen: das setzt das Spiel selbst (geprueft am Code)
inline bool OwnFlag(int f) {
    if (f < 8) return true;                                 // gilt nur bis zum naechsten Kartenwechsel
    if (f >= 0x44C && f < 0x6CC) return true;               // versteckte Items: kommen zufaellig wieder
    if (f >= 0xC30) return true;                            // jeden Tag neu
    static const uint16_t k[] = { 0xAA0, 0xAA4, 0xAC4, 0xAC5, 0xB0D, 0xBB3, 0xBB4, 0xBB5, 0xBB6, 0xBC2, 0xBC3, 0xBC8, 0xBC9, 0xBCA, 0xBD1 };
    for (uint16_t x : k) if (f == x) return true;
    return false;
}
inline bool OwnWork(int w) { return w < 0x4030 || w == 0x4056; }    // Zwischenwerte der Karte; Aussehen der Figuren (Rivale: je nach Spielfigur)
inline bool IsTm(uint16_t i) { return (i >= 328 && i <= 425) || (i >= 618 && i <= 620) || (i >= 690 && i <= 694) || i == 737; }

inline int Ones(uint32_t x) { int n = 0; for (; x; x &= x - 1) n++; return n; }

enum DiffResult { DIFF_OK, DIFF_BADGE, DIFF_MANY };         // Orden passen nicht / mehr geaendert, als ein Kampf es kann
inline DiffResult MakeWin(const Shot &a, const Shot &b, bool probe, uint32_t id, StoryWin &w) {
    memset(&w, 0, sizeof(w));
    w.id = id; w.probe = probe; w.gym = 0xFF;
    w.before = (uint8_t)a.badges; w.after = (uint8_t)b.badges;
    if ((a.badges | b.badges) > 0xFF || (a.badges & ~b.badges) || Ones(b.badges & ~a.badges) != (probe ? 0 : 1)) return DIFF_BADGE;
    for (int f = 0; f < SF_COUNT; f++) {
        if (OwnFlag(f) || a.Flag(f) == b.Flag(f)) continue;
        if (w.nFlags >= SM_FLAGS) return DIFF_MANY;
        w.flags[w.nFlags++] = (uint16_t)(f | (b.Flag(f) ? 0x8000 : 0));
    }
    for (int i = 0; i < SW_COUNT; i++) {
        w.was[i] = a.works[i];
        if (OwnWork(SW_BASE + i) || a.works[i] == b.works[i]) continue;
        if (w.nWorks >= SM_WORKS) return DIFF_MANY;
        w.work[w.nWorks++] = StoryWork{ (uint16_t)(SW_BASE + i), a.works[i], b.works[i] };
    }
    for (int i = 0; i < BAG_SLOTS; i++) {                   // nur was dazukam; verbrauchte Traenke gehen den Mitspieler nichts an
        uint16_t it = b.bag[i][0];
        int n = it ? b.bag[i][1] - a.Has(it) : 0;
        if (n <= 0) continue;
        if (w.nItems >= SM_ITEMS) return DIFF_MANY;
        w.item[w.nItems++] = StoryItem{ it, (uint16_t)n };
    }
    for (int g = 0; g < GYMS; g++) if (memcmp(a.team[g], b.team[g], sizeof(a.team[g]))) w.gym = (uint8_t)g;
    return DIFF_OK;
}

enum Verdict : uint8_t {
    V_NONE, V_DONE,                                         // V_DONE: eingetragen
    V_OK, V_ASK,                                            // passt / passt, aber andere Werte sind verschieden
    V_ALREADY, V_BADGES, V_CLASH, V_BAD, V_DECLINED, V_BAG  // hat den Orden schon / andere Orden / Wert passt nicht / Unsinn / Nein / Beutel voll
};
inline const char *VerdictText(uint8_t v) {
    static const char *k[] = { "-", "eingetragen", "passt", "passt, aber der Stand ist verschieden", "Orden schon da", "andere Orden als der Host",
                               "ein Wert der Handlung passt nicht", "unlesbar", "abgelehnt", "Beutel voll" };
    return v <= V_BAG ? k[v] : "?";
}

// Passt der Sieg in meinen Spielstand? others: wie viele andere Werte der Handlung verschieden sind (die ersten in which)
inline Verdict JudgeWin(const StoryWin &w, const Shot &me, int &others, uint16_t which[SM_OTHERS]) {
    others = 0;
    uint8_t gain = w.after & ~w.before;
    if (w.nFlags > SM_FLAGS || w.nWorks > SM_WORKS || w.nItems > SM_ITEMS || (w.before & ~w.after) || Ones(gain) != (w.probe ? 0 : 1) ||
        (w.gym != 0xFF && w.gym >= GYMS)) return V_BAD;
    for (int i = 0; i < w.nFlags; i++) { int f = w.flags[i] & 0x7FFF; if (f >= SF_COUNT || OwnFlag(f)) return V_BAD; }
    for (int i = 0; i < w.nItems; i++) if (!w.item[i].id || !w.item[i].count || w.item[i].count > 99) return V_BAD;
    bool clash = false;
    static const int MASK = (SW_COUNT + 7) / 8;
    uint8_t changed[MASK];
    memset(changed, 0, sizeof(changed));
    for (int i = 0; i < w.nWorks; i++) {
        int k = w.work[i].id - SW_BASE;
        if (k < 0 || k >= SW_COUNT || OwnWork(w.work[i].id) || w.was[k] != w.work[i].before) return V_BAD;
        changed[k >> 3] |= (uint8_t)(1 << (k & 7));
        if (me.works[k] != w.work[i].before && me.works[k] != w.work[i].after) {
            clash = true;
            if (others < SM_OTHERS) which[others] = w.work[i].id;
            others++;
        }
    }
    for (int k = 0; k < SW_COUNT; k++) {
        if (OwnWork(SW_BASE + k) || (changed[k >> 3] >> (k & 7) & 1) || me.works[k] == w.was[k]) continue;
        if (others < SM_OTHERS) which[others] = (uint16_t)(SW_BASE + k);
        others++;
    }
    if (gain && (me.badges & gain)) return V_ALREADY;
    if (me.badges != w.before) return V_BADGES;
    if (clash) return V_CLASH;
    return others ? V_ASK : V_OK;
}

// Wie viele Stueck ich davon wirklich bekomme: TM und Basis-Items nur, wenn ich sie noch nicht habe
inline int ItemsFor(const StoryItem &it, const Shot &me) { return IsTm(it.id) && me.Has(it.id) ? 0 : it.count; }

// ---- Host: wann ist die Szene vorbei? Erst wenn er eine Weile frei steht. Mit neuem Orden 1 s, sonst 3 s (dann nur Probe)
class StoryWatch {
public:
    enum What { W_WAIT, W_WIN, W_PROBE };
    void Begin() { on = true; free = 0; }
    void Stop() { on = false; }
    bool On() const { return on; }
    What Step(bool isFree, bool newBadge, uint64_t now) {
        if (!on) return W_WAIT;
        if (!isFree) { free = 0; return W_WAIT; }
        if (!free) free = now;
        if (now - free < (newBadge ? 1000u : 3000u)) return W_WAIT;
        on = false;
        return newBadge ? W_WIN : W_PROBE;
    }
private:
    bool on = false;
    uint64_t free = 0;
};

} // namespace Coop
