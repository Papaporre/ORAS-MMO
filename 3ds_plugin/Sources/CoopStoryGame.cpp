#include "CoopStoryGame.hpp"

#include <CTRPluginFramework.hpp>
#include <cstring>

#include "CoopFight.hpp"
#include "GameAddr.hpp"
#include "Log.hpp"

using namespace CTRPluginFramework;
using namespace Coop;

namespace CoopStory {

// Im Spielstand. Belegt an den Skript-Befehlen des Spiels: BadgeSetFlag, FlagSet, WorkSet, ItemAdd, GymSetVictoryInfo
static const u32 SV_BAG = 0x2D4, SV_MISC = 0x3418, SV_EVENT = 0x13140, SV_LOG = 0x1BEB4;
// MegaRingFlagSet, MegaRekkuuzaFlagSet, PlayerSetFieldMenu, ItemSub, BoxGetPokeCount
static const u32 SV_STATUS = 0x129A0, SV_MENU = 0x16AB8, SV_BOX = 0x2F798 + 4;
static const u32 STATUS_MEGA = 0x152, MENU_WORD = 4, PK_SIZE = 0xE8, BOXED = 31 * 30;
static const u32 MISC_BADGES = 0x14, EV_WORKS = 4, EV_FLAGS = 0x2F4, BAG_DATA = 4, LOG_TEAMS = 0x64;
static const u32 VT_EVENT = 0x005DF40C;                      // Omega Rubin 8 Bytes weiter

typedef u32 (*F1)(u32);
typedef u32 (*F2)(u32, u32);
typedef u32 (*F4)(u32, u32, u32, u32);
static u32  fAdd = 0, fCan = 0, fSub = 0, fRing = 0, fMenu = 0;
static bool s_ok = false, s_story = false;

static bool Ok(u32 a, u32 n) {
    return !(a & 3) && Process::CheckAddress(a & ~0xFFFu, MEMPERM_READ) && Process::CheckAddress((a + n - 1) & ~0xFFFu, MEMPERM_READ);
}
static u32 R32(u32 a) { return *(volatile u32 *)a; }

bool Resolve() {
    static const u32 kAdd[8] = { 0xE92D4038, 0xE1A04002, 0xE1A05001, 0xE1A0200D, 0, 0xE3500000, 0, 0xE1D020B0 };   // 0 = Sprung, haengt vom Ort ab
    static const u32 kCan[8] = { 0xE92D4038, 0xE1A05002, 0xE1A04001, 0xE1A0200D, 0, 0xE3500000, 0, 0xE1D010B0 };
    fAdd = GameAddr::Find(0x0046354C, kAdd, 8);
    fCan = GameAddr::Find(0x004EA374, kCan, 8);
    CoopFight::Native n;
    s_ok = fAdd && fCan && CoopFight::GetNative(n);
    static const u32 kSub[10] = { 0xE92D40F8, 0xE1A05002, 0xE1A06000, 0xE1A04001, 0xE1A0200D, 0, 0xE3500000, 0, 0xE1D010B0, 0xE1510004 };
    static const u32 kRing[7] = { 0xE92D4070, 0xE1A04000, 0xE5D0000D, 0xE24DD040, 0xE1A06001, 0xE3500000, 0xE3E05000 };
    static const u32 kMenu[6] = { 0xE3510000, 0xE3A03000, 0xE52D4004, 0x05903004, 0x02033001, 0 };
    fSub = GameAddr::Find(0x004635C8, kSub, 10);
    fRing = GameAddr::Find(0x00464930, kRing, 7);
    fMenu = GameAddr::Find(0x004662A0, kMenu, 6);
    s_story = s_ok && fSub && fRing && fMenu;
    Log::Write("koop: Arenasiege teilen %s, Handlung teilen %s", s_ok ? "bereit" : "AUS, Spielversion passt nicht", s_story ? "bereit" : "AUS");
    return s_ok;
}
bool Ready() { return s_ok; }
bool StoryReady() { return s_story; }

static u32 Save(u32 gm) {
    if (!s_ok || !Ok(gm, 0x18)) return 0;
    u32 sv = R32(gm);
    if (!Ok(sv, 4) || !Ok(sv + SV_BAG, 0xBA8) || !Ok(sv + SV_MISC, 0x20) || !Ok(sv + SV_EVENT, 0x504) || !Ok(sv + SV_LOG, 0xC4) ||
        !Ok(sv + SV_STATUS, 0x158) || !Ok(sv + SV_MENU, 8) || !Ok(sv + SV_BOX, BOXED * PK_SIZE)) return 0;
    u32 vt = R32(sv + SV_EVENT);
    if (vt != VT_EVENT && vt != VT_EVENT + 8) return 0;
    // Die Taschen des Beutels zeigen in ihn selbst hinein: stimmt das, stimmt auch der Ort
    if (R32(sv + SV_BAG + 0xB94) != sv + SV_BAG + BAG_DATA) return 0;
    return sv;
}
int Badges(u32 gm) {
    u32 sv = Save(gm), b = sv ? R32(sv + SV_MISC + MISC_BADGES) : 0x100;
    return b > 0xFF ? -1 : (int)b;
}
bool Read(u32 gm, Shot &s) {
    u32 sv = Save(gm);
    if (!sv) return false;
    memcpy(s.flags, (const void *)(sv + SV_EVENT + EV_FLAGS), sizeof(s.flags));
    memcpy(s.works, (const void *)(sv + SV_EVENT + EV_WORKS), sizeof(s.works));
    memcpy(s.bag, (const void *)(sv + SV_BAG + BAG_DATA), sizeof(s.bag));
    memcpy(s.team, (const void *)(sv + SV_LOG + LOG_TEAMS), sizeof(s.team));
    s.badges = R32(sv + SV_MISC + MISC_BADGES);
    s.mega = *(volatile u16 *)(sv + SV_STATUS + STATUS_MEGA) & 3;
    s.menu = R32(sv + SV_MENU + MENU_WORD);
    u32 party = R32(gm + 0x14), n = Ok(party, 0x1C) ? *(volatile u8 *)(party + 0x18) : 0;
    for (u32 i = 0, p = sv + SV_BOX; i < BOXED; i++, p += PK_SIZE)
        if (R32(p) || *(volatile u16 *)(p + 6)) n++;         // leerer Platz: Schluessel und Pruefsumme 0
    s.pokes = (u16)n;
    return s.badges <= 0xFF;
}

Verdict Apply(u32 gs, const StoryWin &w, const Shot &me) {
    u32 gm = Ok(gs, 0x20) ? R32(gs + 0x1C) : 0, sv = gm ? Save(gm) : 0;
    CoopFight::Native nat;
    if (!sv || w.kind == WIN_PROBE || (w.kind == WIN_STORY && !s_story) || !CoopFight::GetNative(nat)) return V_BAD;
    u32 bag = sv + SV_BAG, heap = ((F1)nat.heap)(8);
    // Erst alles pruefen, dann alles eintragen
    for (int i = 0; i < w.nItems; i++) {
        int n = ItemsFor(w.item[i], me);
        if (n > 0 && !(((F4)fCan)(bag, w.item[i].id, (u32)n, heap) & 0xFF)) return V_BAG;
    }
    for (int i = 0; i < w.nItems; i++) {
        int n = ItemsFor(w.item[i], me);
        if (!n) { Log::Write("koop:   Item %u %s", (unsigned)w.item[i].id, w.item[i].count & ITEM_TAKE ? "hast du nicht mehr" : "hast du schon"); continue; }
        if (n < 0) {
            u32 r = s_story ? ((F4)fSub)(bag, w.item[i].id, (u32)-n, heap) & 0xFF : 0;
            Log::Write("koop:   Item %u x%d %s", (unsigned)w.item[i].id, -n, r ? "abgegeben" : "NICHT abgegeben");
            continue;
        }
        u32 r = ((F4)fAdd)(bag, w.item[i].id, (u32)n, heap) & 0xFF;
        Log::Write("koop:   Item %u x%d %s", (unsigned)w.item[i].id, n, r ? "bekommen" : "FEHLER");
    }
    volatile u8 *flags = (volatile u8 *)(sv + SV_EVENT + EV_FLAGS);
    for (int i = 0; i < w.nFlags; i++) {
        int f = w.flags[i] & 0x7FFF;
        u8 bit = (u8)(1 << (f & 7));
        if (w.flags[i] & 0x8000) flags[f >> 3] |= bit; else flags[f >> 3] &= (u8)~bit;
    }
    volatile u16 *works = (volatile u16 *)(sv + SV_EVENT + EV_WORKS);
    for (int i = 0; i < w.nWorks; i++) works[w.work[i].id - SW_BASE] = w.work[i].after;
    *(volatile u32 *)(sv + SV_MISC + MISC_BADGES) |= w.after & ~w.before;
    if (s_story) {
        u32 st = sv + SV_STATUS, menu = sv + SV_MENU;
        if (w.mega & 1) ((F2)fRing)(st, 1);                  // legt ihn der Spielfigur auch an
        if (w.mega & 2) *(volatile u16 *)(st + STATUS_MEGA) |= 2;
        for (u32 p = 0; p < 6; p++) if (w.menu >> p & 1) ((u32 (*)(u32, u32, s32))fMenu)(menu, p, -1);
        *(volatile u32 *)(menu + MENU_WORD) |= w.menu & 0x07000000;
    }
    if (w.gym < GYMS) {                                      // Siegerteam: das eigene, wie es das Spiel selbst macht
        u16 mine[6];
        CoopFight::Species(gs, mine);
        volatile u16 *t = (volatile u16 *)(sv + SV_LOG + LOG_TEAMS + w.gym * 12u);
        for (int i = 0; i < 6; i++) t[i] = mine[i];
    }
    return V_DONE;
}

} // namespace CoopStory
