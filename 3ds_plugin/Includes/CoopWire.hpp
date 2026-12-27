/*
 * CoopWire.hpp - Koop-Doppelkampf: was die beiden Spiele austauschen (reine Logik, ohne 3DS-Aufrufe)
 *
 * Ein Paket hat neben Kennung und Empfaenger 31 freie Bytes: 3 Kopf (Art, Teil, Teile) + 28 Inhalt. Groessere Nachrichten
 * gehen in Teilen; die Verbindung ist TCP, die Reihenfolge stimmt also immer. Am Ende steht eine CRC32.
 * Test auf dem PC: g++ -std=gnu++11 -I3ds_plugin/Includes tools/test_coop_wire.cpp
 */
#pragma once
#include <cstdint>
#include <cstring>

#include "CoopShare.hpp"
#include "CoopStory.hpp"

namespace Coop {

static const int TEAM_MAX = 3;                  // je Spieler kaempfen die ersten drei
static const int POKE_SIZE = 0xE8 + 0x1C;       // gespeicherte Daten + errechnete Werte (KP, Level ...), wie im Spiel
static const int MOVES = 4;
enum Pos : uint8_t { POS_HOST = 0, POS_FOE1 = 1, POS_GUEST = 2, POS_FOE2 = 3 };   // Plaetze im Doppelkampf

enum Blob : uint8_t { B_NONE = 0, B_TEAM, B_ASK, B_CHOICE, B_OVER, B_RESULT, B_BEATEN,
                      B_FIGHT, B_MON, B_SEED, B_RECORD, B_TAUGHT, B_ACTION,   // ab B_FIGHT: gemeinsames Kampfbild
                      B_STORY, B_STORYACK, B_COUNT };                         // Arenasieg

#pragma pack(push, 1)
struct Team {                                   // Gast -> Host, nach dem Ja
    uint8_t count, female;
    uint8_t pad[2];
    uint8_t poke[TEAM_MAX][POKE_SIZE];
};
struct AskMove { uint16_t id; uint8_t pp, ppMax, flags; };   // flags: Bit 0-3 waehlbare Ziele (Pos), Bit 7 einsetzbar
struct AskMon  { uint16_t species; uint8_t level, hp; };     // hp in %, 0 = besiegt / leer
struct AskSwap { AskMon mon; uint8_t member; };              // species 0 = Platz leer; member = Platz im Team
struct Ask {                                    // Host -> Gast: du bist dran
    uint8_t  id, seconds;
    uint16_t species, hp, hpMax;
    uint8_t  level, flags;                      // ASK_*
    AskMove  move[MOVES];
    AskMon   mon[4];                            // nach Pos
    AskSwap  swap[TEAM_MAX - 1];                // zum Einwechseln
};
struct Choice { uint8_t id, move, target; };    // move ab SWAP: wechseln zu Teamplatz move - SWAP; target 0xFF = keins gewaehlt
struct Over   { uint8_t id; };
struct ResultMon {                              // was der Kampf mit einem Pokemon des Gastes gemacht hat
    uint32_t key;                               // Verschluesselungszahl des Pokemon (bleibt immer gleich; darf 0 oder doppelt sein)
    uint8_t  index;                             // das wievielte der geschickten Pokemon: der Gast weiss, von welchem Teamplatz es kam
    uint32_t exp;                               // gewonnene EP
    uint8_t  ev[6];                             // gewonnene Fleisspunkte: KP, Ang, Vert, SpA, SpV, Init
    uint16_t hp, hpMax;
    uint8_t  sick;
    uint8_t  itemGone;                          // Beere o. ae. im Kampf verbraucht
    uint16_t move[MOVES];
    uint8_t  pp[MOVES];
};
struct Outcome { uint8_t count; ResultMon mon[TEAM_MAX]; };   // Host -> Gast, am Ende des Kampfs

// ---- Gemeinsames Kampfbild (CoopMirror): alles, womit der Gast denselben Kampf noch einmal rechnen kann. Host -> Gast
static const int RECORD_MAX = 48, MONS_MAX = 12;
struct FightHead {                              // aus der Kampf-Vorbereitung des Hosts
    uint8_t  id, hosts, foes, foes2, pals, palIndex[TEAM_MAX], female, multi;   // Anzahl je Seite; multi: schon im Spiel zwei Trainer
    uint16_t trainer[2];
    uint8_t  situ[0x28], enc[0x18], cond[0x28];  // Ort und Wetter / Einblendung und Musik / Bedingungen
    uint8_t  ids[8], lang, name[26];             // wer der Host ist: davon haengen EP und Zutraulichkeit ab
    char     pal[16];                           // so heisst der Gast in diesem Kampf
    uint8_t  config;                            // Texttempo, Kampfstil, Animationen des Hosts: beide Bilder gleich schnell
};
struct FightMon  { uint8_t id, side, index, pad; uint8_t poke[POKE_SIZE]; };   // side: Teilnehmer (Pos)
struct FightSeed { uint8_t id, seed[16]; };     // Startwert des Zufalls
struct Record {                                 // eine Eingabe-Runde, so wie das Spiel sie fuer Kampfvideos aufzeichnet
    uint8_t  id, len;
    uint16_t at;                                // Stelle in der Aufzeichnung
    uint8_t  data[RECORD_MAX];
    uint32_t rng, mons;                         // Pruefsummen in diesem Moment: Zufall, alle Pokemon
    uint16_t hp[MONS_MAX];
};
struct Action { uint8_t id, must, pad[2]; uint32_t act; };      // Gast -> Host: Auswahl aus dem echten Kampfmenue, Format des Spiels
enum { ACT_FIGHT = 1, ACT_ITEM = 2, ACT_SWAP = 3 };             // Bit 0-3; Angriff: Ziel Bit 4-7, Attacke ab 8; Wechsel: Teamplatz ab 7;
inline uint16_t ActItem(uint32_t a) { return (uint16_t)(a >> 7); }   // Item: fuer Teamplatz Bit 4-6, Nummer ab 7, Attackenplatz ab 23
struct Taught { uint8_t id, mon, slot, pad; uint16_t move; };   // Host hat entschieden: Attacke auf Platz slot, 4 = nicht lernen
#pragma pack(pop)

static const uint8_t MOVE_OK = 0x80, NO_TARGET = 0xFF, SWAP = 0x10;
static const uint8_t ASK_CAN_SWAP = 1, ASK_MUST_SWAP = 2;     // darf wechseln / muss jemanden schicken
static const int FRAG = 31, FRAG_DATA = 28;

inline int BlobSize(uint8_t kind) {
    switch (kind) {
        case B_TEAM:   return (int)sizeof(Team);
        case B_ASK:    return (int)sizeof(Ask);
        case B_CHOICE: return (int)sizeof(Choice);
        case B_OVER:   return (int)sizeof(Over);
        case B_RESULT: return (int)sizeof(Outcome);
        case B_BEATEN: return (int)sizeof(Beaten);
        case B_FIGHT:  return (int)sizeof(FightHead);
        case B_MON:    return (int)sizeof(FightMon);
        case B_SEED:   return (int)sizeof(FightSeed);
        case B_RECORD: return (int)sizeof(Record);
        case B_TAUGHT: return (int)sizeof(Taught);
        case B_ACTION: return (int)sizeof(Action);
        case B_STORY:  return (int)sizeof(StoryWin);
        case B_STORYACK: return (int)sizeof(StoryAck);
        default:       return 0;
    }
}
static const int BLOB_MAX = (int)(sizeof(StoryWin) > sizeof(Team) ? sizeof(StoryWin) : sizeof(Team));

inline uint32_t Crc32(const uint8_t *p, int n) {
    uint32_t c = 0xFFFFFFFFu;
    for (int i = 0; i < n; i++) { c ^= p[i]; for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u))); }
    return ~c;
}
inline int Parts(int size) { return (size + 4 + FRAG_DATA - 1) / FRAG_DATA; }

class Sender {
public:
    void Clear() { head = count = 0; }
    int  Pending() const { return count; }
    int  Free() const { return CAP - count; }
    bool Put(uint8_t kind, const void *data) {
        int size = BlobSize(kind), parts = Parts(size);
        if (!size || count + parts > CAP) return false;
        const uint8_t *d = (const uint8_t *)data;
        uint32_t crc = Crc32(d, size);
        for (int i = 0; i < parts; i++) {
            uint8_t *f = q[(head + count++) % CAP];
            memset(f, 0, FRAG);
            f[0] = kind; f[1] = (uint8_t)i; f[2] = (uint8_t)parts;
            for (int j = 0; j < FRAG_DATA; j++) {
                int at = i * FRAG_DATA + j;
                if (at < size) f[3 + j] = d[at];
                else if (at < size + 4) f[3 + j] = (uint8_t)(crc >> (8 * (at - size)));
            }
        }
        return true;
    }
    bool Next(uint8_t out[FRAG]) {
        if (!count) return false;
        memcpy(out, q[head], FRAG);
        head = (head + 1) % CAP;
        count--;
        return true;
    }
private:
    static const int CAP = 192;                 // ein ganzer Kampf: 9 Pokemon des Hosts und der Gegner = 90 Teile
    uint8_t q[CAP][FRAG];
    int head = 0, count = 0;
};

class Receiver {
public:
    void Clear() { kind = 0; next = 0; }
    // Art der fertigen Nachricht oder B_NONE. Danach steht der Inhalt in Data().
    uint8_t Feed(const uint8_t f[FRAG]) {
        uint8_t k = f[0];
        int size = BlobSize(k);
        if (!size || f[2] != Parts(size) || f[1] >= f[2]) { Clear(); return B_NONE; }
        if (f[1] == 0) { kind = k; next = 0; }
        else if (k != kind || f[1] != next) { Clear(); return B_NONE; }
        memcpy(buf + f[1] * FRAG_DATA, f + 3, FRAG_DATA);
        if (++next < f[2]) return B_NONE;
        Clear();
        uint32_t crc = 0;
        for (int i = 0; i < 4; i++) crc |= (uint32_t)buf[size + i] << (8 * i);
        return crc == Crc32(buf, size) ? k : (uint8_t)B_NONE;
    }
    const uint8_t *Data() const { return buf; }
private:
    uint8_t kind = 0, next = 0;
    uint8_t buf[BLOB_MAX + 4 + FRAG_DATA];
};

// Aufzeichnung des Spiels: Kopfbyte (Bit 4-6 Art, 0-3 Anzahl); Art 1 = Eingaben, je Teilnehmer 1 Byte (Bit 5-7 wer, 0-4 wie
// viele) + 4 Byte je Eingabe. Liest wie das Spiel (0xA55AC): true = ab pos kommt etwas, das Teilnehmer who weiterbringt.
inline bool RecordReady(const uint8_t *d, uint32_t pos, uint32_t size, uint8_t who) {
    while (pos < size) {
        uint8_t h = d[pos++], kind = h >> 4 & 7, n = h & 15;
        if (kind == 2) continue;                // Rundenmarke
        if (kind != 1 || !n || n > 4) return true;      // Ende-Zeichen oder Unsinn: das Spiel soll es selbst sehen
        bool mine = false;
        for (int i = 0; i < n; i++) {
            if (pos >= size) return false;
            uint8_t b = d[pos++];
            if (pos + (b & 31) * 4u > size) return false;       // noch nicht ganz da
            mine |= (b >> 5) == who;
            pos += (b & 31) * 4u;
        }
        if (mine) return true;
    }
    return false;
}

// Ziele, die der Mitspieler auf Platz 2 selbst waehlen darf, je nach Zielart der Attacke (0 = das Spiel bestimmt es).
// Zielarten der 6. Generation: 0 ein anderes Pokemon, 1 selbst oder Partner, 2 Partner, 3 ein Gegner
inline uint8_t TargetMask(int type) {
    switch (type) {
        case 0:  return (1 << POS_FOE1) | (1 << POS_FOE2) | (1 << POS_HOST);
        case 1:  return (1 << POS_GUEST) | (1 << POS_HOST);
        case 3:  return (1 << POS_FOE1) | (1 << POS_FOE2);
        default: return 0;
    }
}

// Auswahl des Gastes: Attacke, dann (wenn es mehr als eins gibt) das Ziel
class Picker {
public:
    enum Step : uint8_t { P_OFF, P_MOVE, P_TARGET, P_SWAP };
    enum Pad : uint8_t { UP, DOWN, LEFT, RIGHT, OK, BACK, OTHER };
    void Start(const Ask &a) { ask = a; swap = 0; if (Must()) { step = P_SWAP; return; } step = P_MOVE; if (move >= MOVES || !Usable(move)) for (move = 0; move < MOVES - 1 && !Usable(move); move++) {} }
    void Stop() { step = P_OFF; }
    Step State() const { return step; }
    int  Move() const { return move; }
    int  Target() const { return target; }
    int  Swap() const { return swap; }
    bool Must() const { return (ask.flags & ASK_MUST_SWAP) != 0; }
    bool CanSwap() const { return (ask.flags & (ASK_CAN_SWAP | ASK_MUST_SWAP)) && ask.swap[0].mon.species; }
    const Ask &View() const { return ask; }
    bool Usable(int m) const { return (ask.move[m].flags & MOVE_OK) != 0; }
    uint8_t Mask(int m) const {                 // waehlbare Ziele, die noch stehen
        uint8_t r = 0;
        for (int p = 0; p < 4; p++) if ((ask.move[m].flags >> p & 1) && ask.mon[p].hp) r |= (uint8_t)(1 << p);
        return r;
    }
    // true = fertig, Auswahl in out
    bool Press(Pad k, Choice &out) {
        if (step == P_SWAP) {
            if ((k == BACK || k == OTHER) && !Must()) { step = P_MOVE; return false; }
            if ((k == LEFT || k == RIGHT || k == UP || k == DOWN) && ask.swap[swap ^ 1].mon.species) swap ^= 1;
            if (k != OK || !ask.swap[swap].mon.species) return false;
            out = Choice{ ask.id, (uint8_t)(SWAP + ask.swap[swap].member), NO_TARGET };
            step = P_OFF;
            return true;
        }
        if (step == P_MOVE && k == OTHER) { if (CanSwap()) step = P_SWAP; return false; }
        if (step == P_MOVE) {
            int m = move;
            if (k == LEFT || k == RIGHT) m ^= 1;
            else if (k == UP || k == DOWN) m ^= 2;
            if (m != move) { if (ask.move[m].id) move = m; return false; }
            if (k != OK || !Usable(move)) return false;
            uint8_t mask = Mask(move);
            if (mask & (mask - 1)) {
                step = P_TARGET;
                static const uint8_t first[4] = { POS_FOE1, POS_FOE2, POS_HOST, POS_GUEST };
                for (int i = 0; i < 4; i++) if (mask >> first[i] & 1) { target = first[i]; break; }
                return false;
            }
            uint8_t t = NO_TARGET;
            for (int p = 0; p < 4; p++) if (mask >> p & 1) t = (uint8_t)p;
            out = Choice{ ask.id, (uint8_t)move, t };
            step = P_OFF;
            return true;
        }
        if (step != P_TARGET) return false;
        if (k == BACK) { step = P_MOVE; return false; }
        if (k == OK) { out = Choice{ ask.id, (uint8_t)move, (uint8_t)target }; step = P_OFF; return true; }
        static const uint8_t order[4] = { POS_FOE1, POS_FOE2, POS_HOST, POS_GUEST };
        int at = 0, d = (k == RIGHT || k == DOWN) ? 1 : 3;
        for (int i = 0; i < 4; i++) if (order[i] == target) at = i;
        for (int i = 0; i < 4; i++) { at = (at + d) & 3; if (Mask(move) >> order[at] & 1) { target = order[at]; break; } }
        return false;
    }
private:
    Ask ask = {};
    Step step = P_OFF;
    int move = 0, target = POS_FOE1, swap = 0;
};

// Neue Attacke, aber alle vier Plaetze voll: welche vergessen? Platz 4 = die neue nicht lernen
class Forget {
public:
    enum Step : uint8_t { F_OFF, F_CHOOSE, F_SURE };
    static bool IsHm(uint16_t m) {              // Zerschneider, Fliegen, Surfer, Staerke, Kaskade, Zertruemmerer, Taucher
        static const uint16_t k[] = { 15, 19, 57, 70, 127, 249, 291 };
        for (uint16_t h : k) if (m == h) return true;
        return false;
    }
    void Start(const uint16_t m[MOVES]) { for (int i = 0; i < MOVES; i++) move[i] = m[i]; sel = 0; step = F_CHOOSE; hm = false; }
    void Stop() { step = F_OFF; }
    Step State() const { return step; }
    int  Sel() const { return sel; }
    bool HmHint() const { return hm; }
    // true = entschieden, Platz (0-4) in out
    bool Press(Picker::Pad k, int &out) {
        if (step == F_SURE) {
            if (k == Picker::BACK) step = F_CHOOSE;
            if (k != Picker::OK) return false;
            out = sel;
            step = F_OFF;
            return true;
        }
        if (step != F_CHOOSE) return false;
        hm = false;
        if (k == Picker::OK) { if (sel < MOVES && IsHm(move[sel])) hm = true; else step = F_SURE; }
        else if (k == Picker::BACK) sel = MOVES;
        else if ((k == Picker::LEFT || k == Picker::RIGHT) && sel < MOVES) sel ^= 1;
        else if (k == Picker::DOWN && sel < MOVES) sel = sel < 2 ? sel + 2 : MOVES;
        else if (k == Picker::UP && sel >= 2) sel -= 2;
        return false;
    }
private:
    uint16_t move[MOVES] = {};
    int  sel = 0;
    Step step = F_OFF;
    bool hm = false;
};

} // namespace Coop
