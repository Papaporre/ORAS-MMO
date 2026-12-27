/*
 * CoopStory.hpp - Arenasiege und Kaempfe der Handlung auch fuer den Mitspieler (reine Logik, ohne 3DS-Aufrufe)
 *
 * Was ein Arenaleiter am Spielstand aendert, steht in seinem Skript: Schalter, Werte der Handlung, Orden, TM, Eintrag des
 * Siegerteams. Statt das je Arena nachzubauen, merkt sich der Host den Stand vor dem Kampf und schickt danach den Unterschied.
 * Der Mitspieler uebernimmt ihn ganz oder gar nicht:
 *   - gleiche Orden wie der Host vorher, und jeder geaenderte Wert steht bei ihm so wie beim Host (vorher oder schon nachher)
 *   - stehen andere Werte der Handlung verschieden, wird er gefragt
 * Kaempfe der Handlung (Team Aqua, Rivalen ...) gehen denselben Weg, nur ohne Orden. Verglichen wird mit dem letzten Moment,
 * in dem der Host vor der Szene frei stand: Szenen aendern oft schon vor dem Kampf etwas.
 * Bekommt der Host in der Szene ein Pokemon, wird nichts geteilt: das muss jeder selbst bekommen.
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
static const int BAG_KEY = 400, BAG_TM = 496, BAG_MED = 604;    // Taschen: Items, Basis-Items, TM, Medizin, Beeren
static const int SM_FLAGS = 64, SM_WORKS = 32, SM_ITEMS = 8, SM_OTHERS = 12;

struct Shot {                                               // alles, was ein Arenasieg beruehren kann
    uint8_t  flags[SF_BYTES];
    uint16_t works[SW_COUNT];
    uint32_t badges;
    uint16_t bag[BAG_SLOTS][2];                             // Item, Anzahl
    uint16_t team[GYMS][6];                                 // Siegerteam je Arena
    uint32_t menu;                                          // Seiten des PokeMultiNavi
    uint16_t mega;                                          // Bit 0 Mega-Armreif, Bit 1 Rayquaza
    uint16_t pokes;                                         // Pokemon in Team und Boxen
    bool Flag(int f) const { return flags[f >> 3] >> (f & 7) & 1; }
    int  Has(uint16_t item) const { for (int i = 0; i < BAG_SLOTS; i++) if (bag[i][0] == item) return bag[i][1]; return 0; }
};

#pragma pack(push, 1)
struct StoryWork { uint16_t id, before, after; };
static const uint16_t ITEM_ONCE = 0x4000, ITEM_TAKE = 0x8000, ITEM_NUM = 0x3FF;     // Basis-Item oder TM: nur wenn es fehlt / abgegeben
static const uint32_t MENU_BITS = 0x0700003F;               // Seite vorhanden (0-5), Seite neu (24-26)
enum WinKind : uint8_t { WIN_GYM, WIN_PROBE, WIN_STORY };
struct StoryItem { uint16_t id, count; };
struct StoryWin {                                           // Host -> Mitspieler
    uint32_t id;                                            // je Sieg eine neue Nummer
    uint8_t  kind, before, after, gym;                      // WinKind; before/after: Orden; gym: Eintrag des Siegerteams, 0xFF = keiner
    uint8_t  nFlags, nWorks, nItems, again;                 // again: hatte ihn schon und hat ohne Speichern neu geladen -> immer fragen
    uint16_t zone, zoneEnd;                                 // wo gekaempft wurde / wo der Host danach steht
    uint16_t mega, pad;                                     // neu dazugekommen, wie in Shot
    uint32_t menu;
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
inline bool TrainerFlag(int f) { return f >= 0x6CC && f < 0xAA0; }

inline int Ones(uint32_t x) { int n = 0; for (; x; x &= x - 1) n++; return n; }

enum DiffResult { DIFF_OK, DIFF_BADGE, DIFF_MANY, DIFF_GIFT };   // Orden passen nicht / mehr geaendert, als eine Szene es kann / Pokemon bekommen
inline DiffResult MakeWin(const Shot &a, const Shot &b, WinKind kind, uint32_t id, StoryWin &w) {
    memset(&w, 0, sizeof(w));
    w.id = id; w.kind = kind; w.gym = 0xFF;
    w.before = (uint8_t)a.badges; w.after = (uint8_t)b.badges;
    if ((a.badges | b.badges) > 0xFF || (a.badges & ~b.badges) || Ones(b.badges & ~a.badges) != (kind == WIN_GYM ? 1 : 0)) return DIFF_BADGE;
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
        w.item[w.nItems++] = StoryItem{ it, (uint16_t)((n > 99 ? 99 : n) | (i >= BAG_KEY && i < BAG_MED ? ITEM_ONCE : 0)) };
    }
    for (int i = BAG_KEY; i < BAG_TM; i++) {                // abgegebene Basis-Items (Pakete fuer andere und so weiter)
        uint16_t it = a.bag[i][0];
        int n = it ? a.bag[i][1] - b.Has(it) : 0;
        if (n <= 0) continue;
        if (w.nItems >= SM_ITEMS) return DIFF_MANY;
        w.item[w.nItems++] = StoryItem{ it, (uint16_t)((n > 99 ? 99 : n) | ITEM_TAKE) };
    }
    w.mega = b.mega & ~a.mega & 3;
    w.menu = b.menu & ~a.menu & MENU_BITS;
    for (int g = 0; g < GYMS; g++) if (memcmp(a.team[g], b.team[g], sizeof(a.team[g]))) w.gym = (uint8_t)g;
    return b.pokes > a.pokes ? DIFF_GIFT : DIFF_OK;
}
// Mehr als ein normaler Trainer hinterlaesst? Der setzt nur seinen eigenen Schalter und laesst manchmal ein Item da
inline bool IsStory(const StoryWin &w) {
    if (w.nWorks || w.mega || w.menu) return true;
    for (int i = 0; i < w.nFlags; i++) if (!TrainerFlag(w.flags[i] & 0x7FFF)) return true;
    for (int i = 0; i < w.nItems; i++) if (w.item[i].count & (ITEM_ONCE | ITEM_TAKE)) return true;
    return false;
}

enum Verdict : uint8_t {
    V_NONE, V_DONE,                                         // V_DONE: eingetragen
    V_OK, V_ASK,                                            // passt / passt, aber andere Werte sind verschieden
    V_ALREADY, V_BADGES, V_CLASH, V_BAD, V_DECLINED, V_BAG,
    V_PLACE                                                 // hat es schon / andere Orden / Wert passt nicht / Unsinn / Nein / Beutel voll / nicht beim Host
};
inline const char *VerdictText(uint8_t v) {
    static const char *k[] = { "-", "eingetragen", "passt", "passt, aber der Stand ist verschieden", "schon da", "andere Orden als der Host",
                               "ein Wert der Handlung passt nicht", "unlesbar", "abgelehnt", "Beutel voll", "nicht beim Host" };
    return v <= V_PLACE ? k[v] : "?";
}

// Passt der Sieg in meinen Spielstand? others: wie viele andere Werte der Handlung verschieden sind (die ersten in which)
inline Verdict JudgeWin(const StoryWin &w, const Shot &me, int &others, uint16_t which[SM_OTHERS]) {
    others = 0;
    uint8_t gain = w.after & ~w.before;
    if (w.nFlags > SM_FLAGS || w.nWorks > SM_WORKS || w.nItems > SM_ITEMS || (w.before & ~w.after) || w.kind > WIN_STORY || Ones(gain) != (w.kind == WIN_GYM ? 1 : 0) || (w.mega & ~3) || (w.menu & ~MENU_BITS) ||
        (w.gym != 0xFF && w.gym >= GYMS)) return V_BAD;
    for (int i = 0; i < w.nFlags; i++) { int f = w.flags[i] & 0x7FFF; if (f >= SF_COUNT || OwnFlag(f)) return V_BAD; }
    for (int i = 0; i < w.nItems; i++) {
        int n = w.item[i].count & ITEM_NUM;
        if (!w.item[i].id || !n || n > 99 || (w.item[i].count & 0x3C00) || (w.item[i].count >> 14) == 3) return V_BAD;
    }
    bool clash = false, behind = false, done = w.nWorks || w.nFlags;
    static const int MASK = (SW_COUNT + 7) / 8;
    uint8_t changed[MASK];
    memset(changed, 0, sizeof(changed));
    for (int i = 0; i < w.nWorks; i++) {
        int k = w.work[i].id - SW_BASE;
        if (k < 0 || k >= SW_COUNT || OwnWork(w.work[i].id) || w.was[k] != w.work[i].before) return V_BAD;
        changed[k >> 3] |= (uint8_t)(1 << (k & 7));
        if (me.works[k] != w.work[i].after) done = false;
        if (me.works[k] != w.work[i].before && me.works[k] != w.work[i].after) {
            clash = true;
            if (me.works[k] < w.work[i].after) behind = true;
            if (others < SM_OTHERS) which[others] = w.work[i].id;
            others++;
        }
    }
    for (int k = 0; k < SW_COUNT; k++) {
        if (OwnWork(SW_BASE + k) || (changed[k >> 3] >> (k & 7) & 1) || me.works[k] == w.was[k]) continue;
        if (others < SM_OTHERS) which[others] = (uint16_t)(SW_BASE + k);
        others++;
    }
    for (int i = 0; i < w.nFlags; i++) if (me.Flag(w.flags[i] & 0x7FFF) != !!(w.flags[i] & 0x8000)) done = false;
    if (gain && (me.badges & gain)) return V_ALREADY;
    if (w.kind == WIN_STORY && done) return V_ALREADY;
    if (w.kind == WIN_STORY && clash && !behind && !(w.before & ~me.badges)) return V_ALREADY;   // schon weiter: Werte der Handlung zaehlen hoch
    if (me.badges != w.before) return V_BADGES;
    if (clash) return V_CLASH;
    return others ? V_ASK : V_OK;
}

// Wie viele Stueck ich davon wirklich bekomme (negativ: abgebe). TM und Basis-Items nur, wenn ich sie noch nicht habe
inline int ItemsFor(const StoryItem &it, const Shot &me) {
    int n = it.count & ITEM_NUM, have = me.Has(it.id);
    if (it.count & ITEM_TAKE) return -(have < n ? have : n);
    return (it.count & ITEM_ONCE) && have ? 0 : n;
}

// ---- Host: wann ist die Szene vorbei? Wenn er 1 s am Stueck frei steht. Nicht laenger: sonst zaehlt schon das Naechste mit
class StoryWatch {
public:
    void Begin() { on = true; free = 0; }
    void Stop() { on = false; }
    bool On() const { return on; }
    bool Over(bool isFree, uint64_t now) {
        if (!on) return false;
        if (!isFree) { free = 0; return false; }
        if (!free) free = now;
        if (now - free < 1000) return false;
        on = false;
        return true;
    }
private:
    bool on = false;
    uint64_t free = 0;
};

} // namespace Coop
