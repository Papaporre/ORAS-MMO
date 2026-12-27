#include "CoopFight.hpp"
#include "CoopMirror.hpp"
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
           fTrNew, fTrClass, fTrLoad, fPkSave, fPkLoad, fPkEgg, fPkHp, fWaza,
           fLevel, fExp, fSetExp, fLevelUp, fLearn, fSetHp, fSetSick, fSetPp, fEv, fSetEv, fMaxHp, fSpecies, fMove,
           fGetItem, fSetItem, fItemInfo, fSetMove, fEvBase, fPush, fFadeOut, fFadeIn, fMusic, fMusicBack, fPlace, fEvolves;
static bool s_evoOk = false;
static bool s_ok = false;
static Ref  s_sentMon[TEAM_MAX];                             // Gast: welche Pokemon er dem Host geschickt hat
static int  s_pals = 0;                                      // Host: so viele kaempfen mit
static u8   s_palIndex[TEAM_MAX];                            // ... und das wievielte der geschickten sie sind
static u32  s_key[TEAM_MAX];                                 // Pokemon des Mitspielers im laufenden Kampf

static bool MakeEventTables();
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
        { &fLevel,      0x0014FD1C, "Level",       { 0xE92D4070, 0xE1A04000, 0xE590000C, 0xEB006FD1, 0xE3500000 } },
        { &fExp,        0x00153228, "Exp",         { 0xE92D4070, 0xE1A05000, 0xEB005722, 0xE3A01000, 0xE1A00005 } },
        { &fSetExp,     0x003B53AC, "SetExp",      { 0xE92D4070, 0xE1A04000, 0xE590000C, 0xE1A05001, 0 } },
        { &fLevelUp,    0x003B5408, "LevelUp",     { 0xE92D4070, 0xE1A05001, 0xE1A04000, 0, 0 } },
        { &fLearn,      0x003B50EC, "Learn",       { 0xE92D5FF0, 0xE1A05000, 0xE1A06002, 0xE1A0A001, 0xE590000C } },
        { &fSetHp,      0x0014F424, "SetHp",       { 0xE92D4070, 0xE1A05000, 0xE590000C, 0xE1A04001, 0xEB000F86 } },
        { &fSetSick,    0x0014F814, "SetSick",     { 0xE92D4070, 0xE1A04000, 0xE5900004, 0xE1A05001, 0xE3500000 } },
        { &fSetPp,      0x003B5708, "SetPp",       { 0xE92D41F0, 0xE1A04000, 0xE1A05002, 0xE590000C, 0xE1A06001 } },
        { &fEv,         0x004D2828, "Ev",          { 0xE3510006, 0xE92D4010, 0x379FF101, 0, 0 } },
        { &fSetEv,      0x003B4B64, "SetEv",       { 0xE92D47F0, 0xE1A05002, 0xE1A04000, 0xE1A07001, 0 } },
        { &fMaxHp,      0x00153254, "MaxHp",       { 0xE92D4070, 0xE1A04000, 0xE5900004, 0xE3500000, 0x0A00000B } },
        { &fSpecies,    0x001532E0, "Species",     { 0xE92D4070, 0xE1A05000, 0xEB0056F4, 0xE3A01000, 0xE1A00005 } },
        { &fMove,       0x00153314, "Move",        { 0xE92D4070, 0xE3510004, 0xE1A04001, 0xE1A05000, 0x3A000005 } },
        { &fGetItem,    0x004D2E90, "GetItem",     { 0xE92D4010, 0xE590000C, 0xEBFFFD6B, 0xE6FF0070, 0xE8BD8010 } },
        { &fSetItem,    0x003B54C8, "SetItem",     { 0xE590000C, 0xEAFFF947, 0xE590000C, 0, 0 } },
        { &fItemInfo,   0x00453130, "ItemInfo",    { 0xE3510000, 0x03A00000, 0x012FFF1E, 0xE92D4070, 0xE24DD028 } },
        { &fSetMove,    0x003B54D8, "SetMove",     { 0xE92D41F0, 0xE3510004, 0xE1A04000, 0xE1A05001, 0xE1A07002 } },
        { &fEvBase,     0x00109434, "EvBase",      { 0xE59F301C, 0xE3A02000, 0xE5802004, 0xE5803000, 0xE5802008 } },
        { &fPush,       0x00108CB0, "EvPush",      { 0xE5902000, 0xE5812004, 0xE5801000, 0xE12FFF1E, 0xE92D4038 } },
        { &fFadeOut,    0x0052AFF4, "FadeOut",     { 0xE92D4070, 0xE1A05000, 0, 0xE1A01000, 0xE3A0002C } },
        { &fFadeIn,     0x0052AF0C, "FadeIn",      { 0xE92D4070, 0xE1A05000, 0, 0xE1A01000, 0xE3A00028 } },
        { &fMusic,      0x0044D35C, "Music",       { 0xE1A00001, 0xE1A01002, 0xE92D4010, 0xEB0005AE, 0xE8BD4010 } },
        { &fMusicBack,  0x0044E154, "MusicBack",   { 0xE1A00001, 0xE1A00000, 0xE92D4070, 0xE1A04000, 0xE59F50B8 } },
        { &fPlace,      0x0046D900, "Place",       { 0xE92D4070, 0xE1A04000, 0xE591501C, 0xE3A00000, 0xE5C40000 } },
        { &fEvolves,    0x004D32EC, "Evolves",     { 0xE92D41F0, 0xE1A05000, 0xE1A07001, 0xE1A08002, 0xED2D8B02 } },
    };
    s_ok = true;
    for (const Row &r : k) {
        int n = 5;
        while (!r.sig[n - 1]) n--;                           // 0 = haengt vom Ort ab, wird nicht verglichen
        *r.fn = GameAddr::Match(r.at, r.sig, n) ? r.at : GameAddr::Find(r.at, r.sig, n);
        if (!*r.fn) { s_ok = false; Log::Write("koop: %s passt nicht (0x%08lX)", r.name, (unsigned long)r.at); }
    }
    s_evoOk = s_ok && MakeEventTables();
    Log::Write("koop: Entwicklung nach dem Kampf %s", s_evoOk ? "bereit" : "aus");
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
        if (CanFight(Mon(own, i))) {
            u8 *p = t.poke[t.count];
            ((F2)fPkSave)(R32(Mon(own, i) + 0xC), (u32)p);
            memcpy(&s_sentMon[t.count].key, p, 4);
            s_sentMon[t.count++].slot = (u8)i;
        }
    return t.count > 0;
}

void Species(u32 gs, u16 out[6]) {
    memset(out, 0, 12);
    u32 own = s_ok ? OwnParty(gs) : 0;
    for (int i = 0, n = 0; own && i < Count(own); i++)
        if (!((F2)fPkEgg)(Mon(own, i), 2)) out[n++] = (u16)((F1)fSpecies)(R32(Mon(own, i) + 0xC));
}

static u8 Percent(u32 hp, u32 max) { return !hp || !max ? 0 : hp >= max ? 100 : (u8)(hp * 100 / max ? hp * 100 / max : 1); }
static u32 MoveAt(u32 acc, int i) { return ((F2)fMove)(acc, (u32)i) & 0xFFFF; }

// EP gutschreiben. Level fuer Level, damit keine Attacke uebersprungen wird; am Ende gilt die genaue Summe.
static void AddExp(u32 mon, u32 acc, Gain &g, const Ref &ref, Extra &x) {
    u32 before = ((F1)fExp)(acc), total = before + g.exp;
    ((F2)fSetExp)(mon, total);                               // rechnet Level und Werte neu, hoechstens Level 100
    int to = (int)(((F1)fLevel)(mon) & 0xFF);
    if (to <= g.from) return;
    ((F2)fSetExp)(mon, before);
    for (int lv = g.from; lv < to; lv++) {
        ((F2)fLevelUp)(mon, 1);
        u32 seq = 0;
        for (int guard = 0; guard < 12; guard++) {
            u16 waza[2] = {};
            u32 what = ((F3)fLearn)(mon, (u32)&seq, (u32)waza);   // 0 gelernt, 1 kein Platz, 2 kann es schon, 3 fertig
            if (what == 0) g.learned = waza[0];
            else if (what == 1) { g.missed = waza[0]; if (x.misses < 8) x.miss[x.misses++] = Missed{ ref, waza[0] }; }
            else if (what != 2) break;
        }
    }
    ((F2)fSetExp)(mon, total);
}

// Pokemon im eigenen Team wiederfinden: zuerst auf seinem Platz, sonst (umsortiert) an der Verschluesselungszahl; die ersten
// vier Bytes sind nie verschluesselt. Die Zahl allein reicht nicht: selbst erstellte Pokemon haben oft alle dieselbe oder 0.
static bool Is(u32 own, int i, u32 key) {
    u32 a = R32(Mon(own, i) + 0xC), raw = R32(a + 8);
    return Ok(raw) && R32(raw) == key && (((F1)fSpecies)(a) & 0xFFFF);
}
static u32 Find(u32 own, const Ref &r) {
    if (r.slot < Count(own) && Is(own, r.slot, r.key)) return Mon(own, r.slot);
    for (int i = 0; i < Count(own); i++) if (Is(own, i, r.key)) return Mon(own, i);
    return 0;
}

int Apply(u32 gs, const Outcome &r, Gain *out, Extra &x) {
    memset(&x, 0, sizeof(x));
    u32 own = s_ok ? OwnParty(gs) : 0;
    if (!own) return -1;
    int n = 0;
    for (int k = 0; k < r.count && k < TEAM_MAX; k++) {
        const ResultMon &m = r.mon[k];
        Ref ref = { m.key, 0xFF };
        if (m.index < TEAM_MAX && s_sentMon[m.index].key == m.key) ref = s_sentMon[m.index];
        u32 mon = Find(own, ref);
        if (!mon) { Log::Write("koop: Pokemon %08lX nicht mehr im Team", (unsigned long)m.key); continue; }
        u32 acc = R32(mon + 0xC);
        Gain &g = out[n++];
        memset(&g, 0, sizeof(g));
        g.species = (u16)((F1)fSpecies)(acc);
        g.exp = m.exp;
        g.from = (u8)((F1)fLevel)(mon);
        for (int i = 0; i < MOVES; i++) for (int j = 0; j < MOVES; j++)   // AP gehoeren zur Attacke, nicht zum Platz
            if (m.move[i] && MoveAt(acc, j) == m.move[i]) ((F3)fSetPp)(mon, (u32)j, m.pp[i]);
        for (int i = 0; i < 6; i++) if (m.ev[i])              // Grenzen (252 / 510) prueft das Spiel
            ((F3)fSetEv)(mon, (u32)i, (((F2)fEv)(mon, (u32)i) & 0xFF) + m.ev[i]);
        if (m.exp && g.from < 100) AddExp(mon, acc, g, ref, x);
        g.to = (u8)((F1)fLevel)(mon);
        if (g.to > g.from) x.grownMon[x.grown++] = ref;
        if (m.itemGone && ((F1)fGetItem)(mon)) { Log::Write("koop: Item %u ist verbraucht", (unsigned)((F1)fGetItem)(mon)); ((F2)fSetItem)(mon, 0); }
        u32 max = ((F1)fMaxHp)(acc) & 0xFFFF, hp = m.hp;
        if (hp && max > m.hpMax) hp += max - m.hpMax;         // Zuwachs beim Aufleveln
        if (hp > max) hp = max;
        ((F2)fSetHp)(mon, hp);
        ((F2)fSetSick)(acc, hp ? m.sick : 0);
        g.hp = Percent(hp, max);
        Log::Write("koop: Pokemon %u (Platz %u, %08lX): +%lu EP, Level %u auf %u, KP %u%%", (unsigned)g.species, (unsigned)ref.slot + 1,
                   (unsigned long)m.key, (unsigned long)g.exp, (unsigned)g.from, (unsigned)g.to, (unsigned)g.hp);
    }
    // Niemand mehr kampffaehig: alle heilen, wie nach einer Niederlage. Sonst stuende der Gast ohne Kaempfer in der Welt.
    bool any = false;
    for (int i = 0; i < Count(own); i++) any |= CanFight(Mon(own, i));
    if (!any && n) {
        for (int i = 0; i < Count(own); i++) {
            u32 mon = Mon(own, i), acc = R32(mon + 0xC);
            if (((F2)fPkEgg)(mon, 2)) continue;
            ((F2)fSetHp)(mon, 0xFFFF);
            ((F2)fSetSick)(acc, 0);
            for (int j = 0; j < MOVES; j++) if (MoveAt(acc, j)) ((F3)fSetPp)(mon, (u32)j, 0xFF);
        }
        x.healed = true;
    }
    return n;
}

// ---- Neue Attacke bei vier belegten Plaetzen
bool AskForget(u32 gs, const Missed &m, LearnView &v) {
    u32 own = s_ok ? OwnParty(gs) : 0, mon = own ? Find(own, m.mon) : 0;
    if (!mon) return false;
    u32 acc = R32(mon + 0xC);
    memset(&v, 0, sizeof(v));
    int empty = -1;
    for (int i = 0; i < MOVES; i++) {
        v.move[i] = (u16)MoveAt(acc, i);
        if (v.move[i] == m.move) return false;               // kann es inzwischen
        if (!v.move[i] && empty < 0) empty = i;
    }
    if (empty >= 0) { Learn(gs, m, empty); return false; }
    v.species = (u16)((F1)fSpecies)(acc);
    v.level = (u8)((F1)fLevel)(mon);
    return true;
}
void Learn(u32 gs, const Missed &m, int slot) {
    u32 own = s_ok ? OwnParty(gs) : 0, mon = own ? Find(own, m.mon) : 0;
    if (!mon || slot < 0 || slot >= MOVES) return;
    Log::Write("koop: Attacke %u statt %u gelernt", (unsigned)m.move, (unsigned)MoveAt(R32(mon + 0xC), slot));
    ((F3)fSetMove)(mon, (u32)slot, m.move);                  // setzt auch die AP der neuen Attacke
}

// =============================================================================================
// Entwicklung. Das Spiel macht sie im Ereignis nach einem Kampf (Zustand 4: der Reihe nach pruefen und die Szene zeigen).
// Genau das legen wir an, mit eigener Startfunktion, und fassen es in "Karte ausblenden / einblenden", so wie es die
// Tausch-Szene von der Karte aus macht.
// =============================================================================================
typedef u32 (*F5)(u32, u32, u32, u32, u32);
static const u32 VT_AFTER = 0x005DF09C;                      // Ereignis nach dem Kampf: 1 loeschen, 2 darf, 3 Beginn, 4 Ablauf, 5 Ende
static const u32 BGM_EVOLVE = 0x1002C;
static u32 s_vtAfter[10], s_vtFrame[10];
static Ref s_evoMon[TEAM_MAX];
static int s_nEvo = 0;

static bool EvolvesNow(u32 gs, u32 own, u32 mon) {
    u32 place[16] = {}, route = 0;
    u16 to[2] = {};
    ((F3)fPlace)((u32)place, gs, 0);
    return (((F5)fEvolves)(mon, (u32)place, own, (u32)to, (u32)&route) & 0xFF) != 0;
}
bool CanEvolve(u32 gs, const Ref *mons, int n) {
    u32 own = s_evoOk ? OwnParty(gs) : 0;
    for (int i = 0; own && i < n; i++) { u32 mon = Find(own, mons[i]); if (mon && EvolvesNow(gs, own, mon)) return true; }
    return false;
}

static u32 NewEvent(u32 size, const u32 *vt) {
    u32 heap = ((F1)fHeap)(8), ev = ((F2)fNew)(size, heap);
    if (!ev) return 0;
    memset((void *)ev, 0, size);
    ((F2)fEvBase)(ev, heap);
    W32(ev, (u32)vt);
    return ev;
}
static u32 AfterBegin(u32 ev, u32) { W32(ev + 0x48, 4); return 0; }
static u32 FrameBegin(u32, u32) { return 0; }
static u32 FrameMain(u32 ev, u32 gs) {
    u32 step = R32(ev + 0x18), events = R32(gs + 0x18);
    W32(ev + 0x18, step + 1);
    u32 gm = R32(gs + 0x1C);
    if (step == 0) {
        ((F3)fMusic)(R32(gm + 0x24), BGM_EVOLVE, 10);        // merkt sich die Musik der Karte
        ((F1)fFadeOut)(events);
    } else if (step == 1) {
        u32 own = OwnParty(gs), after = own ? NewEvent(0x80, s_vtAfter + 2) : 0;
        if (after) {
            for (int i = 0; i < s_nEvo; i++) for (int k = 0; k < Count(own); k++)
                if (Mon(own, k) == Find(own, s_evoMon[i])) W8(after + 0x3C + k, 1);      // "ist aufgelevelt"
            ((F2)fPush)(events, after);
        }
        Log::Write("koop: Entwicklung %s", after ? "laeuft" : "abgebrochen");
    } else if (step == 2) {
        ((F1)fFadeIn)(events);
        ((F2)fMusicBack)(R32(gm + 0x24), 0xFFFFFFFF);
    } else return 1;                                         // fertig
    return 0;
}
static bool MakeEventTables() {
    static const u32 kMain[4] = { 0xE92D4FF0, 0xE1A04000, 0xE24DD04C, 0xE1A0A001 };
    if (!Ok(VT_AFTER - 8, 40) || !GameAddr::Match(R32(VT_AFTER + 0x10), kMain, 4)) return false;
    for (int i = 0; i < 10; i++) s_vtAfter[i] = s_vtFrame[i] = R32(VT_AFTER - 8 + i * 4);
    s_vtAfter[2 + 3] = (u32)AfterBegin;
    s_vtFrame[2 + 3] = (u32)FrameBegin;
    s_vtFrame[2 + 4] = (u32)FrameMain;
    return true;
}
void Evolve(u32 gs, const Ref *mons, int n) {
    u32 ev = s_evoOk ? NewEvent(0x20, s_vtFrame + 2) : 0;
    if (!ev) return;
    s_nEvo = n < TEAM_MAX ? n : TEAM_MAX;
    for (int i = 0; i < s_nEvo; i++) s_evoMon[i] = mons[i];
    ((F2)fPush)(R32(gs + 0x18), ev);
    Log::Write("koop: Entwicklung beginnt");
}

// Namen in einen Textpuffer des Spiels schreiben (+4 Zeichen, +8 Platz, +0xA Laenge)
void PutName(u32 str, const char *name) {
    if (!Ok(str, 0x10)) return;
    u32 to = R32(str + 4);
    int cap = R16(str + 8), n = 0;
    if (!Ok(to & ~3u) || cap < 2) return;
    for (; name[n] && n < cap - 1; n++) W16(to + n * 2, (u8)name[n]);
    W16(to + n * 2, 0);
    W16(str + 0xA, (u16)n);
}

bool GetNative(Native &n) {
    n = Native{ fHeap, fNew, fDelete, fPartyNew, fPartyFree, fTrNew, fTrClass, fTrLoad, fPkSave, fPkLoad, fMove, fSetMove, fPush, fItemInfo };
    return s_ok;
}
int Pals(const u8 *&index) { index = s_palIndex; return s_pals; }

// Vorbereitung: +0 Art, +1 Regel (0 Einzel, 1 Doppel), +0x48 Funk, +0x49 Mehrspieler (3 = mit Partner, 4 = zwei Trainer),
// +0x4C.. Teams und +0x6C.. Trainer nach Teilnehmer (0 Host, 1 Gegner, 2 Partner, 3 zweiter Gegner)
Built Build(u32 ev, u32 gs, const Team *team, const char *name) {
    if (!s_ok || !Ok(ev, 0x290)) return UNCHANGED;
    u32 setup = R32(ev + 0x20), own = OwnParty(gs);
    if (!own || !Ok(setup, 0x100) || R8(setup) != 1 || R8(setup + 1) > 1 || R8(setup + 0x48) || R8(setup + 0x4B)) return UNCHANGED;
    u8 multi = R8(setup + 0x49);
    u32 mine = R32(setup + 0x4C), foe = R32(setup + 0x50), tr = R32(setup + 0x70), gm = R32(gs + 0x1C);
    if ((multi != 0 && multi != 3 && multi != 4) || !Ok(mine, 0x1C) || !Ok(foe, 0x1C) || !Ok(tr, 0x38) || (R32(ev + 0x27C) & 1)) return UNCHANGED;
    int foes = Count(foe);
    if (foes < 1 || foes > 6 || (multi && (!R32(setup + 0x58) || !R32(setup + 0x78)))) return UNCHANGED;
    if (multi == 3 && (!Ok(R32(setup + 0x54), 0x1C) || !Ok(R32(setup + 0x58), 0x1C) || Count(R32(setup + 0x58)) < 1 || !R32(setup + 0x74))) return UNCHANGED;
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
    memset(s_key, 0, sizeof(s_key));
    for (int i = 0; i < team->count && i < TEAM_MAX; i++) {
        ((F2)fPkLoad)(R32(Mon(pal, pals) + 0xC), (u32)team->poke[i]);
        if (!CanFight(Mon(pal, pals))) { Log::Write("koop: Pokemon %d des Mitspielers kann nicht kaempfen", i + 1); continue; }
        memcpy(&s_key[pals], team->poke[i], 4);
        s_palIndex[pals++] = (u8)i;
    }
    if (!pals) { FreeParty(pal); Log::Write("koop: Team des Mitspielers unbrauchbar"); return UNCHANGED; }
    s_pals = pals;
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
    if (multi == 3) {                                        // jemand aus der Handlung stand schon neben uns: der Mitspieler loest ihn ab
        FreeParty(R32(setup + 0x54));
        Log::Write("koop: Mitspieler kaempft statt des Partners der Handlung");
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
static const u32 OFF_EXP = 0x324D0, OFF_FINISH = 0x15378, OFF_SICK = 0x735FC, OFF_GLOBALS = 0x15A00;    // EP ausrechnen, Teams zurueckschreiben, Status
static const u32 OFF_GIVE = 0x6A39C, OFF_DOWN = 0x25590, OFF_LATE = 0x6BC94;   // EP verteilen (Team, Tabelle) / nach jedem Besiegten / nachgeholt
static const u32 ITEM_SHED_SHELL = 0x127, NOT_HELD = 5;
static u32 THINK_MS = 45000;                                 // mit gemeinsamem Kampfbild laenger: der Gast ist etwas hinterher
void SlowMode(bool on) { THINK_MS = on ? 120000 : 45000; }

static Mutex s_m;
static volatile bool s_run = false;
static bool s_hooked = false, s_told = false;
static u32  s_base = 0, s_event = 0;
static u8   s_id = 0;
static bool s_open = false, s_answered = false;             // Frage gestellt / Antwort da
static bool s_must = false;                                  // die Frage ist: wen schickst du als naechstes?
static u64  s_since = 0;
static Choice s_choice;
static u32    s_action = 0;                                   // statt s_choice: Auswahl aus dem echten Menue

typedef u32 (*AiFn)(u32 client, u32 *seq);

static u32 Front(u32 con, int client) {                     // Kaempfer eines Teilnehmers: vorderstes Pokemon seines Teams
    u32 party = con + 4 + client * 0x1C;
    return R8(party + 0x18) ? R32(party) : 0;
}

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

// =============================================================================================
// EP und Endstand fuer das Team des Mitspielers
// =============================================================================================
struct ExpRow { u32 exp; u16 ev[6]; u8 bonus, share, pad[2]; };      // ev: KP, Ang, Vert, Init, SpA, SpV
static_assert(sizeof(ExpRow) == 20, "Tabelle des Spiels");
static ExpRow s_gain[TEAM_MAX];
static bool   s_sent = false;

typedef u32 (*ExpFn)(u32 ctx, u32 flow, u32 party, u32 dead, ExpRow *out);

} // namespace CoopFight
// Die Originale nach unserem Haken: ihre ersten beiden Befehle, dann hinter den Haken springen
extern "C" {
u32 g_coopExpGo = 0, g_coopFinishGo = 0, g_coopGiveGo = 0, g_coopLateGo = 0;
__attribute__((naked, noinline)) u32 CoopGiveOrig(u32, u32) {
    asm volatile("push {r3-r7, lr}\n mov r4, r0\n ldr ip, =g_coopGiveGo\n ldr pc, [ip]\n .ltorg\n");
}
__attribute__((naked, noinline)) u32 CoopLateOrig(u32) {
    asm volatile("push {r4-r11, lr}\n sub sp, sp, #0x14\n ldr ip, =g_coopLateGo\n ldr pc, [ip]\n .ltorg\n");
}
__attribute__((naked, noinline)) u32 CoopExpOrig(u32, u32, u32, u32, void *) {
    asm volatile("push {r0-r11, lr}\n sub sp, sp, #0x4C\n ldr ip, =g_coopExpGo\n ldr pc, [ip]\n .ltorg\n");
}
__attribute__((naked, noinline)) u32 CoopFinishOrig(u32) {
    asm volatile("push {r4-r11, lr}\n sub sp, sp, #0x14\n ldr ip, =g_coopFinishGo\n ldr pc, [ip]\n .ltorg\n");
}
}
namespace CoopFight {

// Ein Gegner ist besiegt. Das Spiel rechnet nur fuer das Team des Hosts; wir lassen es dasselbe fuer das zweite Team tun.
static ExpRow s_round[6];                                    // Team von Teilnehmer 2, nach Platz: seit dem letzten Verteilen
static u32 ExpHook(u32 ctx, u32 flow, u32 party, u32 dead, ExpRow *out) {
    u32 r = CoopExpOrig(ctx, flow, party, dead, out);
    if ((!s_run && !CoopMirror::Watching()) || party != R32(flow + 8) + 4) return r;
    static ExpRow row[6];
    u32 pal = party + 2 * 0x1C;
    CoopExpOrig(ctx, flow, pal, dead, row);
    for (int i = 0; i < R8(pal + 0x18) && i < 6; i++) {
        int m = R8(R32(pal + i * 4) + 0x19) - 6;             // Nummern 6-11 = Teilnehmer 2; durch Wechsel aendert sich der Platz
        if (m < 0 || m >= TEAM_MAX || !row[i].exp) continue;
        ExpRow &t = s_round[i];                              // zusammenzaehlen wie das Spiel (0x2569C)
        t.exp += row[i].exp;
        for (int k = 0; k < 6; k++) t.ev[k] = (u16)(t.ev[k] + row[i].ev[k]);
        if (!t.bonus) t.bonus = row[i].bonus;
        if (!row[i].share) t.pad[0] = 0;
        s_gain[m].exp += row[i].exp;
        for (int k = 0; k < 6; k++) s_gain[m].ev[k] = (u16)(s_gain[m].ev[k] + row[i].ev[k]);
    }
    return r;
}

// Der Kampf ist vorbei und das Spiel schreibt die Teams zurueck: den Endstand des Mitspielers schicken
// Das Spiel verteilt EP nur an das Team des Spielers. Direkt danach geben wir sie mit derselben Funktion auch Teilnehmer 2:
// Meldung, Level, Werte und neue Attacken kommen dann vom Spiel. Beim Gast laeuft genau dasselbe, sonst wichen die Kaempfe ab.
static u32 s_expBase = 0;
static void StartRound() { memset(s_round, 0, sizeof(s_round)); for (ExpRow &t : s_round) t.pad[0] = 1; }
static u32 GiveRound(u32 flow) {
    bool any = false;
    for (const ExpRow &t : s_round) any |= t.exp != 0;
    if (!any || (!s_run && !CoopMirror::Watching())) return 0;
    Log::Write("koop: EP im Kampf fuer den Mitspieler: %lu / %lu / %lu ...", (unsigned long)s_round[0].exp, (unsigned long)s_round[1].exp, (unsigned long)s_round[2].exp);
    u32 r = ((F3)(s_expBase + OFF_GIVE))(flow, R32(flow + 8) + 4 + 2 * 0x1C, (u32)s_round);
    Log::Write("koop: ... verteilt");
    return r;
}
static u32 GiveHook(u32 flow, u32 side) { StartRound(); u32 r = CoopGiveOrig(flow, side); return r | GiveRound(flow); }
static u32 LateHook(u32 flow) { StartRound(); u32 r = CoopLateOrig(flow); return r | GiveRound(flow); }

bool HookLiveExp(u32 base) {
    static const u32 kExp[4]  = { 0xE92D4FFF, 0xE24DD04C, 0xE3A03000, 0xE1A02003 };
    static const u32 kGive[4] = { 0xE92D4FF0, 0xE24DD04C, 0xE1A07001, 0xE1A06002 };
    static const u32 kDown[4] = { 0xE92D40F8, 0xE1A04000, 0xE1A05001, 0xE5900004 };
    static const u32 kLate[4] = { 0xE92D4FF0, 0xE24DD014, 0xE1A04000, 0xE3A00000 };
    if (!GameAddr::Match(base + OFF_GIVE, kGive, 4) || !GameAddr::Match(base + OFF_DOWN, kDown, 4) || !GameAddr::Match(base + OFF_LATE, kLate, 4)) return false;
    if (R32(base + OFF_EXP) != 0xE51FF004 && !(GameAddr::Match(base + OFF_EXP, kExp, 4) && Jump(base + OFF_EXP, (u32)ExpHook, g_coopExpGo))) return false;
    s_expBase = base;
    return Jump(base + OFF_DOWN, (u32)GiveHook, g_coopGiveGo) && Jump(base + OFF_LATE, (u32)LateHook, g_coopLateGo);
}

static u32 FinishHook(u32 mm) {
    if (s_run && !s_sent) {
        s_sent = true;
        static Outcome r;
        memset(&r, 0, sizeof(r));
        u32 pal = mm + 0x428 + 4 + 2 * 0x1C;
        for (int i = 0; i < R8(pal + 0x18) && i < 6 && r.count < TEAM_MAX; i++) {
            u32 p = R32(pal + i * 4);
            int m = R8(p + 0x19) - 6;
            if (m < 0 || m >= s_pals) continue;
            ResultMon &o = r.mon[r.count++];
            const ExpRow &g = s_gain[m];
            static const u8 order[6] = { 0, 1, 2, 4, 5, 3 };  // Tabelle -> Reihenfolge der Schreibfunktion (Init zuletzt)
            o.key = s_key[m]; o.index = s_palIndex[m]; o.exp = g.exp;
            for (int k = 0; k < 6; k++) o.ev[k] = (u8)(g.ev[order[k]] > 252 ? 252 : g.ev[order[k]]);
            o.hp = R16(p + 0x10); o.hpMax = R16(p + 0xE);
            o.sick = o.hp ? (u8)((F1)(s_base + OFF_SICK))(p) : 0;
            // Wie das Spiel bei einem selbst: Verbrauchbares, das weg ist, bleibt weg; alles andere kommt zurueck
            u32 had = ((F1)fGetItem)(R32(p)) & 0xFFFF, info = R32(R32(s_base + OFF_GLOBALS) + 0x5C);
            o.itemGone = had && R16(p + 0x12) != had && ((F3)fItemInfo)(info, had, 0x11) != 0;
            for (int k = 0; k < MOVES; k++) { o.move[k] = R16(p + 0x116 + k * 14); o.pp[k] = R8(p + 0x118 + k * 14); }
            Log::Write("koop: Endstand Pokemon %u (%08lX): +%lu EP, KP %u/%u", (unsigned)R16(p + 0xC), (unsigned long)o.key,
                       (unsigned long)o.exp, (unsigned)o.hp, (unsigned)o.hpMax);
        }
        bool ok = SendBlob(B_RESULT, &r);
        Log::Write("koop: Endstand geschickt (%u Pokemon, EP %lu/%lu/%lu, %s)", (unsigned)r.count, (unsigned long)s_gain[0].exp,
                   (unsigned long)s_gain[1].exp, (unsigned long)s_gain[2].exp, ok ? "ok" : "FEHLER");
    }
    return CoopFinishOrig(mm);
}

// Sprung an den Anfang einer Funktion des Kampfmoduls schreiben. Das Modul wird je Kampf neu geladen: danach ist es weg.
bool Jump(u32 at, u32 to, u32 &go) {
    go = at + 8;
    __sync_synchronize();
    u32 code[2] = { 0xE51FF004, to };                        // ldr pc, [pc, #-4]
    return SafePatch::Code(at, code, sizeof(code)) && R32(at) == code[0] && R32(at + 4) == to;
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
        if (s_action) c.move = (u8)(SWAP + (s_action >> 7 & 7));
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

// Auswahl aus dem echten Menue: der Gast hatte dabei denselben Kampf vor sich, trotzdem nichts ungeprueft uebernehmen
static bool ApplyAction(u32 client, u32 act) {
    u32 kind = act & 0xF, con = R32(client + 8), team = con + 4 + 2 * 0x1C;
    Ask a;
    MakeAsk(client, a);
    if (kind == ACT_SWAP) { Choice c = { 0, (u8)(SWAP + (act >> 7 & 7)), NO_TARGET }; return Apply(client, c); }
    if (kind == ACT_ITEM) {
        if (!ActItem(act) || (act >> 4 & 7) >= R8(team + 0x18)) return false;
        W32(R32(client + 0x10), act);
        return true;
    }
    if (kind != ACT_FIGHT) return false;
    u32 waza = act >> 8 & 0xFFFF;
    for (const AskMove &m : a.move) if (m.id == waza && (m.flags & MOVE_OK)) { W32(R32(client + 0x10), act); return true; }
    return false;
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
    u32 act;
    {
        Lock l(s_m);
        got = s_answered;
        c = s_choice;
        act = s_action;
    }
    if (got) {
        if (s_since && (act ? ApplyAction(client, act) : Apply(client, c))) {
            if (act) Log::Write("koop: Mitspieler waehlt im Kampfmenue %08lX", (unsigned long)act);
            else if (c.move >= SWAP) Log::Write("koop: Mitspieler wechselt zu Teamplatz %u", (unsigned)c.move - SWAP + 1);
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
    memset(s_gain, 0, sizeof(s_gain)); s_sent = false;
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

u32 BattleModule() {
    u32 a = R32(LIT_A), b = R32(LIT_B);
    if (a == GameAddr::RoUnresolved() || b == GameAddr::RoUnresolved() || a < OFF_A) return 0;  // noch nicht geladen
    return b == a - OFF_A + OFF_B && !((a - OFF_A) & 0xFFF) ? a - OFF_A : 0;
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
    static const u32 kExp[4] = { 0xE92D4FFF, 0xE24DD04C, 0xE3A03000, 0xE1A02003 };
    static const u32 kFinish[4] = { 0xE92D4FF0, 0xE24DD014, 0xE1A09000, 0xE5900010 };
    static const u32 kSick[4] = { 0xE5901020, 0xE3110007, 0x13A00001, 0x1A00000E };
    bool exp = GameAddr::Match(base + OFF_EXP, kExp, 4) && GameAddr::Match(base + OFF_FINISH, kFinish, 4) && GameAddr::Match(base + OFF_SICK, kSick, 4) &&
               Jump(base + OFF_EXP, (u32)ExpHook, g_coopExpGo) && Jump(base + OFF_FINISH, (u32)FinishHook, g_coopFinishGo);
    Log::Write("koop: EP und KP fuer den Mitspieler %s", exp ? "an" : "AUS");
    const u32 next[2] = { base + OFF_NEXT_SLOT1, base + OFF_NEXT_SLOT2 };
    if (s_hooked) for (u32 at : next)
        if (R32(at) != base + OFF_NEXT || !SafePatch::Code32(at, (u32)NextHook)) Log::Write("koop: naechstes Pokemon bleibt KI (%08lX)", (unsigned long)at);
    if (s_hooked) CoopMirror::HostModule(base);
    Log::Write("koop: EP im Kampf %s", exp && s_hooked && CoopMirror::HookTeach(base) && HookLiveExp(base) ? "an" : "AUS");
    Log::Write("koop: Kampfmodul bei %08lX, Steuerung durch den Mitspieler %s", (unsigned long)base, s_hooked ? "an" : "AUS");
}

void OnChoice(const Choice &c) {
    Lock l(s_m);
    if (!s_run || !s_open || s_answered || c.id != s_id) return;
    s_choice = c;
    s_action = 0;
    s_answered = true;
}
void OnAction(const Action &a) {
    Lock l(s_m);
    if (!s_run || !s_open || s_answered || a.id != s_id || !a.act) return;
    s_action = a.act;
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
