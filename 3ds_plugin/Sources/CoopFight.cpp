#include "CoopFight.hpp"
#include "GameAddr.hpp"
#include "Log.hpp"
#include "SafePatch.hpp"
#include <cstring>

using namespace CTRPluginFramework;
using namespace Coop;

namespace CoopFight {

static inline u32 R32(u32 a) { return *(volatile u32 *)a; }
static inline u16 R16(u32 a) { return *(volatile u16 *)a; }
static inline u8  R8(u32 a)  { return *(volatile u8 *)a; }
static inline void W32(u32 a, u32 v) { *(volatile u32 *)a = v; }
static inline void W16(u32 a, u16 v) { *(volatile u16 *)a = v; }
static inline void W8(u32 a, u8 v)   { *(volatile u8 *)a = v; }
static bool Ok(u32 a, u32 len = 4) {
    return a && !(a & 3) && Process::CheckAddress(a & ~0xFFFu, MEMPERM_READ) && Process::CheckAddress((a + len - 1) & ~0xFFFu, MEMPERM_READ);
}

// ---- Funktionen des Spiels
typedef u32 (*F1)(u32);
typedef u32 (*F2)(u32, u32);
typedef u32 (*F3)(u32, u32, u32);
typedef u32 (*F4)(u32, u32, u32, u32);
typedef u32 (*F6)(u32, u32, u32, u32, u32, u32);
static u32 fHeap, fNew, fDelete, fPartyNew, fPartyFree, fPartyAdd, fPartyClear, fPartyCopy,
           fTrNew, fTrClass, fTrLoad, fPkSave, fPkLoad, fPkEgg, fPkHp, fWaza;
static bool s_ok = false;

bool Resolve() {
    struct Row { u32 *fn; u32 at; const char *name; u32 sig[5]; };
    static const Row k[] = {
        { &fHeap,       0x0012BB5C, "Heap",        { 0xE92D4010, 0xE59F403C, 0xE3500000, 0xA59410CC, 0xA1510000 } },
        { &fNew,        0x00123480, "new",         { 0xE92D4070, 0xE1A05000, 0xE5910000, 0xE1A04001, 0xE590101C } },
        { &fDelete,     0x002FF8C0, "delete",      { 0xE3500000, 0x012FFF1E, 0xE92D4070, 0xE1A04000, 0xE5100020 } },
        { &fPartyNew,   0x00112A04, "PartyNew",    { 0xE92D4070, 0xE1A05000, 0xE3A00000, 0xE24DD008, 0xE5C50019 } },
        { &fPartyFree,  0x003B65C8, "PartyFree",   { 0xE92D4070, 0xE3A04000, 0xE1A05000, 0xE1A06004, 0xE7950104 } },
        { &fPartyAdd,   0x003B645C, "PartyAdd",    { 0xE92D4070, 0xE1A05000, 0xE1A04001, 0xE1A00001, 0 } },
        { &fPartyClear, 0x003B63A0, "PartyClear",  { 0xE92D4070, 0xE1A05000, 0xE3A04000, 0xE7950104, 0 } },
        { &fPartyCopy,  0x003B6428, "PartyCopy",   { 0xE92D4070, 0xE1A06000, 0xE1A05001, 0xE3A04000, 0xE7951104 } },
        { &fTrNew,      0x001F036C, "TrainerNew",  { 0xE92D4070, 0xE1A04000, 0xE1A05001, 0xE3A00000, 0xE1A01000 } },
        { &fTrClass,    0x001F019C, "TrainerClass",{ 0xE92D40F0, 0xE24DD00C, 0xE1A04000, 0xE1A07001, 0xE1A06002 } },
        { &fTrLoad,     0x003675CC, "TrainerLoad", { 0xE92D47F0, 0xE1A04000, 0xE28D0020, 0xE1A06003, 0xE89000A0 } },
        { &fPkSave,     0x003B31E4, "PokeSave",    { 0xE92D41F0, 0xE28160E8, 0xE1A04000, 0xE1D050DD, 0xE1A07001 } },
        { &fPkLoad,     0x003B34CC, "PokeLoad",    { 0xE92D4070, 0xE1B06001, 0xE28150E8, 0xE1A04000, 0x0A00000A } },
        { &fPkEgg,      0x004D2E20, "PokeEgg",     { 0xE92D4070, 0xE1A04000, 0xE590000C, 0xE1A06001, 0 } },
        { &fPkHp,       0x00153174, "PokeHp",      { 0xE92D4070, 0xE1A04000, 0xE5900004, 0xE3500000, 0x0A00000B } },
        { &fWaza,       0x00169184, "Waza",        { 0xE92D41F0, 0xE1A04000, 0xE1A05001, 0xE59F007C, 0xE1540000 } },
    };
    s_ok = true;
    for (const Row &r : k) {
        int n = r.sig[4] ? 5 : 4;
        *r.fn = GameAddr::Match(r.at, r.sig, n) ? r.at : GameAddr::Find(r.at, r.sig, n);
        if (!*r.fn) { s_ok = false; Log::Write("koop: %s passt nicht (0x%08lX)", r.name, (unsigned long)r.at); }
    }
    Log::Write("koop: Doppelkampf %s", s_ok ? "bereit" : "AUS, Spielversion passt nicht");
    return s_ok;
}

// ---- Team (Party): +0..0x14 sechs Pokemon, +0x18 Anzahl, +0x19 vorderstes. Pokemon: +0xC Zugriff auf die Daten
static int  Count(u32 party) { return R8(party + 0x18); }
static u32  Mon(u32 party, int i) { return R32(party + i * 4); }
static bool CanFight(u32 mon) { return mon && !((F2)fPkEgg)(mon, 2) && (((F1)fPkHp)(R32(mon + 0xC)) & 0xFFFF); }   // 2 = Ei oder kaputt
static u32  Make(u32 size, u32 ctor, u32 heap) { u32 p = ((F2)fNew)(size, heap); return p ? ((F2)ctor)(p, heap) : 0; }
static u32  NewParty(u32 heap) { return Make(0x1C, fPartyNew, heap); }
static void FreeParty(u32 p) { if (p) { ((F1)fPartyFree)(p); ((F1)fDelete)(p); } }

static u32 OwnParty(u32 gs) {
    if (!Ok(gs, 0x20)) return 0;
    u32 gm = R32(gs + 0x1C);
    if (!Ok(gm, 0x18)) return 0;
    u32 p = R32(gm + 0x14);
    if (!Ok(p, 0x1C) || Count(p) < 1 || Count(p) > 6) return 0;
    for (int i = 0; i < Count(p); i++) if (!Ok(Mon(p, i), 0x10) || !Ok(R32(Mon(p, i) + 0xC), 0x10)) return 0;
    return p;
}

bool ReadTeam(u32 gs, Team &t) {
    memset(&t, 0, sizeof(t));
    u32 own = s_ok ? OwnParty(gs) : 0;
    if (!own) return false;
    for (int i = 0; i < Count(own) && t.count < TEAM_MAX; i++)
        if (CanFight(Mon(own, i))) ((F2)fPkSave)(R32(Mon(own, i) + 0xC), (u32)t.poke[t.count++]);
    return t.count > 0;
}

// Namen in einen Textpuffer des Spiels schreiben (+4 Zeichen, +8 Platz, +0xA Laenge)
static void PutName(u32 str, const char *name) {
    if (!Ok(str, 0x10)) return;
    u32 to = R32(str + 4);
    int cap = R16(str + 8), n = 0;
    if (!Ok(to & ~3u) || cap < 2) return;
    for (; name[n] && n < cap - 1; n++) W16(to + n * 2, (u8)name[n]);
    W16(to + n * 2, 0);
    W16(str + 0xA, (u16)n);
}

// Vorbereitung: +0 Art, +1 Regel (0 Einzel, 1 Doppel), +0x48 Funk, +0x49 Mehrspieler (3 = mit Partner, 4 = zwei Trainer),
// +0x4C.. Teams und +0x6C.. Trainer nach Teilnehmer (0 Host, 1 Gegner, 2 Partner, 3 zweiter Gegner)
Built Build(u32 ev, u32 gs, const Team *team, const char *name) {
    if (!s_ok || !Ok(ev, 0x290)) return UNCHANGED;
    u32 setup = R32(ev + 0x20), own = OwnParty(gs);
    if (!own || !Ok(setup, 0x100) || R8(setup) != 1 || R8(setup + 1) > 1 || R8(setup + 0x48) || R8(setup + 0x4B)) return UNCHANGED;
    u8 multi = R8(setup + 0x49);
    u32 mine = R32(setup + 0x4C), foe = R32(setup + 0x50), tr = R32(setup + 0x70), gm = R32(gs + 0x1C);
    if ((multi != 0 && multi != 4) || !Ok(mine, 0x1C) || !Ok(foe, 0x1C) || !Ok(tr, 0x38) || (R32(ev + 0x27C) & 1)) return UNCHANGED;
    int foes = Count(foe);
    if (foes < 1 || foes > 6 || (multi == 4 && (!R32(setup + 0x58) || !R32(setup + 0x78)))) return UNCHANGED;
    int use[6], n = 0;
    for (int i = 0; i < Count(own); i++) if (CanFight(Mon(own, i))) use[n++] = i;
    if (!n) return UNCHANGED;

    if (!team || !team->count) {                             // allein
        if (multi || R8(setup + 1) || n < 2) return UNCHANGED;
        if (foes == 1) ((F2)fPartyAdd)(foe, Mon(foe, 0));    // ein einzelnes Pokemon bekommt einen Zwilling
        W8(setup + 1, 1);
        return DOUBLE;
    }

    u32 heap = ((F1)fHeap)(8);                               // derselbe Speicher, den das Spiel fuer den Kampf nimmt
    // 1. Mitspieler. Stimmt an seinen Daten etwas nicht, bleibt der Kampf, wie er war.
    u32 pal = NewParty(heap);
    if (!pal) return UNCHANGED;
    int pals = 0;
    for (int i = 0; i < team->count && i < TEAM_MAX; i++) {
        ((F2)fPkLoad)(R32(Mon(pal, pals) + 0xC), (u32)team->poke[i]);
        if (CanFight(Mon(pal, pals))) pals++;
    }
    if (!pals) { FreeParty(pal); Log::Write("koop: Team des Mitspielers unbrauchbar"); return UNCHANGED; }
    W8(pal + 0x18, (u8)pals);
    W8(pal + 0x19, 0);
    u32 palTr = Make(0x38, fTrNew, heap);
    if (!palTr) { FreeParty(pal); return UNCHANGED; }
    ((F3)fTrClass)(palTr, heap, team->female ? 0x80 : 0x7F); // Trainerklassen der beiden Spielfiguren
    W32(palTr + 0xC, 0x87);                                  // KI fuer den Notfall: mit Doppelkampf-Verstand
    W8(palTr + 0x17, 0);
    PutName(R32(palTr + 0x28), name);

    // 2. Zweiter Gegner: derselbe Trainer mit der anderen Haelfte des Teams
    if (!multi) {
        u32 foe2 = NewParty(heap), tr2 = Make(0x38, fTrNew, heap), all = NewParty(heap);
        if (!foe2 || !tr2 || !all) { Log::Write("koop: kein Speicher fuer den Doppelkampf"); return UNCHANGED; }
        W32(setup + 0x58, foe2);
        W32(setup + 0x78, tr2);
        ((F6)fTrLoad)(setup, gm, 3, foe2, R32(tr + 8), heap);
        W32(tr2 + 0xC, R32(tr + 0xC));
        W32(tr2 + 0x20, R32(tr + 0x20));                     // Worte nach dem Kampf
        W32(tr2 + 0x24, R32(tr + 0x24));
        W8(tr2 + 0x17, 0);                                   // Preisgeld nur einmal
        ((F2)fPartyCopy)(all, foe);
        ((F1)fPartyClear)(foe);
        ((F1)fPartyClear)(foe2);
        for (int i = 0; i < foes; i++) ((F2)fPartyAdd)(i & 1 ? foe2 : foe, Mon(all, i));
        if (foes == 1) ((F2)fPartyAdd)(foe2, Mon(all, 0));
        FreeParty(all);
    }
    W32(setup + 0x54, pal);
    W32(setup + 0x74, palTr);

    // 3. Eigenes Team: nur die ersten drei. Das Spiel kennt das von Himmelskaempfen und schreibt danach genau diese zurueck.
    if (n > TEAM_MAX) n = TEAM_MAX;
    if (n != Count(own)) {
        u32 part = NewParty(heap);
        if (part) {
            for (int i = 0; i < n; i++) { ((F2)fPartyAdd)(part, Mon(own, use[i])); W8(ev + 0x274 + i, (u8)use[i]); }
            ((F2)fPartyCopy)(mine, part);
            W8(mine + 0x19, 0);
            FreeParty(part);
            W32(ev + 0x27C, R32(ev + 0x27C) | 1);
        }
    }
    W8(setup + 1, 1);
    W8(setup + 0x49, 3);
    return PARTNER;
}

// =============================================================================================
// Entscheidung des Partners
// =============================================================================================
static const u32 LIT_A = 0x0019C1D4, OFF_A = 0x2F6C, LIT_B = 0x0019C0BC, OFF_B = 0x340A8;   // Verweise von code.bin auf DllBattle
static const u32 OFF_AI = 0xD0C8, OFF_AI_SLOT = 0xDBCAC, OFF_AUTO_TARGET = 0x77C84;
static const u32 OFF_NEXT = 0xE31C, OFF_NEXT_SLOT1 = 0xDBCE4, OFF_NEXT_SLOT2 = 0xDBD00;   // naechstes Pokemon: nach K.o. / nach Attacken wie Kehrtwende
static const u32 OFF_BENCH = 0x79034, OFF_HELD = 0x79458, OFF_ITEM = 0x796BC;             // wer kann rein, wird es festgehalten, getragenes Item
static const u32 ITEM_SHED_SHELL = 0x127, NOT_HELD = 5;
static const u32 THINK_MS = 45000;

static Mutex s_m;
static volatile bool s_run = false;
static bool s_hooked = false, s_told = false;
static u32  s_base = 0, s_event = 0;
static u8   s_id = 0;
static bool s_open = false, s_answered = false;             // Frage gestellt / Antwort da
static bool s_must = false;                                  // die Frage ist: wen schickst du als naechstes?
static u64  s_since = 0;
static Choice s_choice;

typedef u32 (*AiFn)(u32 client, u32 *seq);

static u32 Front(u32 con, int client) {                     // Kaempfer eines Teilnehmers: vorderstes Pokemon seines Teams
    u32 party = con + 4 + client * 0x1C;
    return R8(party + 0x18) ? R32(party) : 0;
}
static u8 Percent(u32 hp, u32 max) { return !hp || !max ? 0 : hp >= max ? 100 : (u8)(hp * 100 / max ? hp * 100 / max : 1); }

static void MakeAsk(u32 client, Ask &a, bool must = false) {
    memset(&a, 0, sizeof(a));
    u32 con = R32(client + 8), ai = R32(client + 0x1C8), mon = must ? Front(con, 2) : R32(client + 0xC);
    if (!mon) return;
    a.id = s_id;
    a.seconds = THINK_MS / 1000;
    a.species = R16(mon + 0xC); a.level = R8(mon + 0x18); a.hp = R16(mon + 0x10); a.hpMax = R16(mon + 0xE);
    u32 team = con + 4 + 2 * 0x1C;
    u8 list[8] = {};
    int free = (int)(((F2)(s_base + OFF_BENCH))(client, (u32)list) & 0xFF);
    for (int i = 0, k = 0; i < free && i < 6 && k < TEAM_MAX - 1; i++) {
        u32 m = list[i] < R8(team + 0x18) ? R32(team + list[i] * 4) : 0;
        if (m) a.swap[k++] = AskSwap{ { R16(m + 0xC), R8(m + 0x18), Percent(R16(m + 0x10), R16(m + 0xE)) }, list[i] };
    }
    if (must) a.flags = ASK_MUST_SWAP;
    else {
        u32 who[2] = {};
        if (((F2)(s_base + OFF_ITEM))(mon, R32(client + 0x40)) == ITEM_SHED_SHELL ||
            ((F4)(s_base + OFF_HELD))(client, mon, (u32)&who[0], (u32)&who[1]) == NOT_HELD) a.flags = ASK_CAN_SWAP;
    }
    int n = must ? 0 : R8(mon + 0x152);
    for (int i = 0; i < n && i < MOVES; i++) {
        u32 w = mon + 0x11C + i * 14;
        AskMove &m = a.move[i];
        m.id = R16(w); m.pp = R8(w + 2); m.ppMax = R8(w + 3);
        if (m.id && m.pp && R8(ai + 0x198 + i)) m.flags = MOVE_OK | TargetMask((int)(((F2)fWaza)(m.id, 0x1B) & 0xFF));
    }
    for (int p = 0; p < 4; p++) {
        u32 f = Front(con, p);
        if (f) { a.mon[p].species = R16(f + 0xC); a.mon[p].level = R8(f + 0x18); a.mon[p].hp = Percent(R16(f + 0x10), R16(f + 0xE)); }
    }
}

// Antwort in den Befehl des Spiels uebersetzen. false = passt nicht (dann entscheidet die KI)
static bool Apply(u32 client, const Choice &c) {
    Ask a;
    MakeAsk(client, a);
    if (c.move >= SWAP) {
        for (const AskSwap &w : a.swap) if ((a.flags & ASK_CAN_SWAP) && w.mon.species && w.member == c.move - SWAP) {
            W32(R32(client + 0x10), 3 | (u32)w.member << 7);   // 3 = wechseln, eigener Platz 0, Teamplatz
            return true;
        }
        return false;
    }
    if (c.move >= MOVES || !(a.move[c.move].flags & MOVE_OK)) return false;
    u32 mon = R32(client + 0xC), waza = a.move[c.move].id, target;
    if (c.target < 4 && (a.move[c.move].flags >> c.target & 1) && a.mon[c.target].hp) target = c.target;
    else target = ((F4)(s_base + OFF_AUTO_TARGET))(R32(client), R32(client + 8), mon, waza) & 0xF;
    W32(R32(client + 0x10), 1 | target << 4 | waza << 8);    // 1 = Attacke, Ziel, Nummer der Attacke
    return true;
}

static void NewQuestion(u64 now, bool must) {
    Lock l(s_m);
    s_id++; s_open = true; s_answered = false; s_must = must; s_since = now;
}

// Naechstes Pokemon des Mitspielers. Die Funktion des Spiels entscheidet zuerst selbst; ihr Ergebnis bleibt stehen, bis der
// Mitspieler jemanden schickt, und gilt, wenn er nicht antwortet.
static u32 NextHook(u32 client, u32 *seq) {
    AiFn orig = (AiFn)(s_base + OFF_NEXT);
    if (!s_run || R8(client + 0x90) != 2) return orig(client, seq);
    u64 now = osGetTime();
    u32 cmd = client + 0xF4;
    if (!s_open || !s_must) {
        u32 r = orig(client, seq);
        if (!r || R8(client + 0xA0) != 1 || (R32(cmd) & 0xF) != 3 || !FighterHere()) return r;
        Ask a;
        NewQuestion(now, true);
        MakeAsk(client, a, true);
        if (!a.swap[1].mon.species) { Lock l(s_m); s_open = false; return r; }     // nur einer uebrig: nichts zu waehlen
        SendBlob(B_ASK, &a);
        Log::Write("koop: Mitspieler schickt sein naechstes Pokemon (#%u)", (unsigned)a.id);
        return 0;
    }
    Choice c;
    bool got;
    {
        Lock l(s_m);
        got = s_answered;
        c = s_choice;
    }
    if (got) {
        Ask a;
        MakeAsk(client, a, true);
        for (const AskSwap &w : a.swap) if (w.mon.species && c.move == SWAP + w.member) {
            W32(cmd, (R32(cmd) & 0x7F) | (u32)w.member << 7);
            Log::Write("koop: Mitspieler schickt Teamplatz %u", (unsigned)w.member + 1);
        }
    } else {
        if (now - s_since <= THINK_MS && FighterHere()) return 0;
        Log::Write("koop: keine Auswahl, KI schickt jemanden");
        Over o = { s_id };
        SendBlob(B_OVER, &o);
    }
    Lock l(s_m);
    s_open = false;
    return 1;
}

static u32 AiHook(u32 client, u32 *seq) {
    AiFn orig = (AiFn)(s_base + OFF_AI);
    if (!s_run || R8(client + 0x90) != 2) return orig(client, seq);
    if (*seq != 2) {                                         // 0/1: das Spiel klaert erst, ob ueberhaupt etwas zu waehlen ist
        if (s_open) { Lock l(s_m); s_open = false; }
        return orig(client, seq);
    }
    u64 now = osGetTime();
    if (!s_open) {
        Ask a;
        NewQuestion(now, false);
        MakeAsk(client, a);
        SendBlob(B_ASK, &a);
        Log::Write("koop: Mitspieler ist dran (#%u, Pokemon %u, KP %u/%u)", (unsigned)a.id, (unsigned)a.species, (unsigned)a.hp, (unsigned)a.hpMax);
    }
    Choice c;
    bool got;
    {
        Lock l(s_m);
        got = s_answered;
        c = s_choice;
    }
    if (got) {
        if (s_since && Apply(client, c)) {
            if (c.move >= SWAP) Log::Write("koop: Mitspieler wechselt zu Teamplatz %u", (unsigned)c.move - SWAP + 1);
            else Log::Write("koop: Mitspieler waehlt Attacke %u, Ziel %u", (unsigned)c.move + 1, (unsigned)c.target);
            Lock l(s_m);
            s_open = false;
            *seq = 3;
            return 0;
        }
        if (s_since) { Log::Write("koop: Auswahl passt nicht, KI waehlt"); s_since = 0; }
        return orig(client, seq);
    }
    if (s_since && (now - s_since > THINK_MS || !FighterHere())) {
        Log::Write("koop: keine Auswahl, KI waehlt");
        Over o = { s_id };
        SendBlob(B_OVER, &o);
        s_since = 0;
    }
    return s_since ? 0 : orig(client, seq);                  // 0 = naechstes Bild wieder
}

void Begin(u32 ev) {
    Lock l(s_m);
    s_event = ev; s_run = true; s_hooked = false; s_told = false; s_open = false; s_answered = false;
}
bool Running() { return s_run; }
void End() {
    if (!s_run) return;
    {
        Lock l(s_m);
        s_run = false; s_open = false;
    }
    Over o = { 0 };
    SendBlob(B_OVER, &o);
    Log::Write("koop: Doppelkampf vorbei");
}

void HookBattleModule() {
    if (!s_run || s_hooked || s_told) return;
    u32 a = R32(LIT_A), b = R32(LIT_B);
    if (a == GameAddr::RoUnresolved() || b == GameAddr::RoUnresolved() || a < OFF_A) return;   // Modul noch nicht geladen
    u32 base = a - OFF_A;
    static const u32 kAi[4] = { 0xE92D4FF0, 0xE1A04000, 0xE24DD02C, 0xE1A05001 };
    static const u32 kTarget[4] = { 0xE92D47F0, 0xE24DD010, 0xE1A08000, 0xE1A07002 };
    static const u32 kNext[4] = { 0xE92D4FF0, 0xE24DD01C, 0xE1A04000, 0xE280A0A2 };
    static const u32 kBench[4] = { 0xE92D5FF0, 0xE1A06000, 0xE3A09001, 0xE1A0B001 };
    static const u32 kHeld[4] = { 0xE92D4FF0, 0xE1A06000, 0xE1A08001, 0xE24DD00C };
    static const u32 kItem[4] = { 0xE92D4010, 0xE1A04000, 0xE5910290, 0xE3500000 };
    if (b != base + OFF_B || (base & 0xFFF) || !GameAddr::Match(base + OFF_NEXT, kNext, 4) || !GameAddr::Match(base + OFF_BENCH, kBench, 4) ||
        !GameAddr::Match(base + OFF_HELD, kHeld, 4) || !GameAddr::Match(base + OFF_ITEM, kItem, 4) || !GameAddr::Match(base + OFF_AI, kAi, 4) || !GameAddr::Match(base + OFF_AUTO_TARGET, kTarget, 4)) {
        s_told = true;
        Log::Write("koop: Kampfmodul passt nicht (%08lX), Partner bleibt KI", (unsigned long)base);
        return;
    }
    u32 slot = R32(base + OFF_AI_SLOT);
    if (slot == (u32)AiHook) { s_base = base; s_hooked = true; return; }
    if (slot != base + OFF_AI) return;                       // wird gerade noch eingerichtet
    s_base = base;
    s_hooked = SafePatch::Code32(base + OFF_AI_SLOT, (u32)AiHook) && R32(base + OFF_AI_SLOT) == (u32)AiHook;
    if (!s_hooked) s_told = true;
    const u32 next[2] = { base + OFF_NEXT_SLOT1, base + OFF_NEXT_SLOT2 };
    if (s_hooked) for (u32 at : next)
        if (R32(at) != base + OFF_NEXT || !SafePatch::Code32(at, (u32)NextHook)) Log::Write("koop: naechstes Pokemon bleibt KI (%08lX)", (unsigned long)at);
    Log::Write("koop: Kampfmodul bei %08lX, Steuerung durch den Mitspieler %s", (unsigned long)base, s_hooked ? "an" : "AUS");
}

void OnChoice(const Choice &c) {
    Lock l(s_m);
    if (!s_run || !s_open || s_answered || c.id != s_id) return;
    s_choice = c;
    s_answered = true;
}

bool Choosing(int &left) {
    Lock l(s_m);
    if (!s_run || !s_open || s_answered || !s_since) return false;
    s64 ms = (s64)THINK_MS - (s64)(osGetTime() - s_since);
    left = ms > 0 ? (int)(ms / 1000) : 0;
    return true;
}

} // namespace CoopFight
