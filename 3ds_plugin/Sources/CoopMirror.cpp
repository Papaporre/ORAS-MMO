#include "CoopMirror.hpp"
#include "CoopFight.hpp"
#include "CoopKeys.hpp"
#include "GameAddr.hpp"
#include "Log.hpp"
#include "SafePatch.hpp"
#include <CTRPluginFramework.hpp>
#include <cstring>

using namespace CTRPluginFramework;
using namespace Coop;

namespace CoopMirror {

static inline u32 R32(u32 a) { return *(volatile u32 *)a; }
static inline u16 R16(u32 a) { return *(volatile u16 *)a; }
static inline u8  R8(u32 a)  { return *(volatile u8 *)a; }
static inline void W32(u32 a, u32 v) { *(volatile u32 *)a = v; }
static inline void W8(u32 a, u8 v)   { *(volatile u8 *)a = v; }
static bool Ok(u32 a, u32 len = 4) {
    return a && !(a & 3) && Process::CheckAddress(a & ~0xFFFu, MEMPERM_READ) && Process::CheckAddress((a + len - 1) & ~0xFFFu, MEMPERM_READ);
}
typedef u32 (*F1)(u32);
typedef u32 (*F2)(u32, u32);
typedef u32 (*F3)(u32, u32, u32);
typedef u32 (*F6)(u32, u32, u32, u32, u32, u32);

// ---- Spiel
static CoopFight::Native N;
static u32  fCallNew, fSetupNew, fSetupFree, fAfterBattle, fRandom, fAnim, fBagSub;
static bool s_ok = false;
static bool s_early = false;                                 // Host legt den Startwert selbst fest, der Gast kann sofort laden
static u32 RandomHook(u32 state);
static u32 AnimHook(u32 config);
static bool s_animOk = false;
static u32 s_unused = 0;
// ---- DllBattle.cro (Abstand vom Anfang des Moduls)
static const u32 OFF_GLOBALS = 0x15A00, OFF_PAYLOAD = 0x7A960;
static const u32 OFF_RECORD = 0xBF88, SLOT_RECORD = 0xDBD4C, SLOT_RECORD_REPLAY = 0xDBD5C;    // Befehl "Eingaben aufzeichnen"
static const u32 OFF_REPLAY = 0xE5C0;                        // Wiedergabe: naechste Eingabe eines Teilnehmers lesen
static const u32 SLOT_REPLAY[4] = { 0xDBCB4, 0xDBCEC, 0xDBD08, 0xDBD24 };   // Zug, naechstes Pokemon (2x), Rest
static const u32 OFF_MENU[3] = { 0xD8D8, 0x751F4, 0x11158 };                // dieselben Fragen, wie sie ein Spieler am Geraet bekommt
static const u32 OFF_BAR = 0x72E90, SLOT_ISREPLAY = 0xE57BC + 0xD8, OFF_ISREPLAY = 0xD24B4;   // Wiedergabe-Leiste / "ist Wiedergabe?" der Anzeige
static const u32 OFF_TEACH = 0x514C;                         // Anzeige "will Attacke lernen", mit Rueckfragen
static const u32 kReplay[4] = { 0xE92D41F0, 0xE1A04000, 0xE24DD008, 0xE5910000 };
static const u32 kRecord[4] = { 0xE92D40F8, 0xE1A05000, 0xE1A0100D, 0xE5900054 };
static const u32 kTeach[4]  = { 0xE92D41F0, 0xE1A04000, 0xE24DD050, 0xE5910000 };
static const u32 kPayload[4] = { 0xE92D4070, 0xE1A04001, 0xE59F1050, 0xE7D11000 };
typedef u32 (*ClientFn)(u32 client, u32 *seq);               // 0 = naechstes Bild wieder, sonst fertig

static const u32 EV_SIZE = 0x290, EV_SETUP = 0x30, EV_SITU = 0x248, REC_MAX = 0xC00;
static const int TEACH_ASK = 5, TEACH_NEXT = 1, TEACH_DONE = 2;

} // namespace CoopMirror
extern "C" {
u32 g_coopRandomGo = 0;
__attribute__((naked, noinline)) u32 CoopRandomOrig(u32) {
    asm volatile("push {r4-r6, lr}\n mov r4, r0\n ldr ip, =g_coopRandomGo\n ldr pc, [ip]\n .ltorg\n");
}
}
namespace CoopMirror {

bool Resolve() {
    struct Row { u32 *fn; u32 at; const char *name; u32 sig[5]; };
    static const Row k[] = {
        { &fCallNew,     0x003DB520, "BattleCall",  { 0xE92D4010, 0, 0xE3A01000, 0xE59FC048, 0xE3A020FF } },
        { &fSetupNew,    0x001D6E0C, "SetupNew",    { 0xE92D47F0, 0xE24DD008, 0xE1A04000, 0xE1A08001, 0xE5900050 } },
        { &fSetupFree,   0x001D7C0C, "SetupFree",   { 0xE92D41F0, 0xE3A04000, 0xE1A05000, 0xE1A08004, 0xE0856104 } },
        { &fAfterBattle, 0x00367D14, "AfterBattle", { 0xE92D4010, 0xE1A04000, 0xE3A000F1, 0, 0xE59F0014 } },
        { &fAnim,        0x004EA078, "Animation",   { 0xE5900004, 0xE1A00E00, 0xE1A00FA0, 0xE12FFF1E, 0xE5900004 } },
        { &fBagSub,      0x004635C8, "BagSub",      { 0xE92D40F8, 0xE1A05002, 0xE1A06000, 0xE1A04001, 0xE1A0200D } },
        { &fRandom,      0x001122EC, "Random",      { 0xE92D4070, 0xE1A04000, 0, 0xE1A05000, 0xE1A01000 } },
    };
    s_ok = CoopFight::GetNative(N);
    for (const Row &r : k) {
        *r.fn = GameAddr::Match(r.at, r.sig, 5) ? r.at : GameAddr::Find(r.at, r.sig, 5);
        if (!*r.fn) { s_ok = false; Log::Write("bild: %s passt nicht", r.name); }
    }
    if (s_ok && !s_early) s_early = CoopFight::Jump(fRandom, (u32)RandomHook, g_coopRandomGo);
    if (s_ok && !s_animOk) s_animOk = CoopFight::Jump(fAnim, (u32)AnimHook, s_unused);
    Log::Write("bild: gemeinsames Kampfbild %s%s", s_ok ? "bereit" : "AUS", s_ok && !s_early ? " (Startwert erst spaeter)" : "");
    return s_ok;
}

// ---- Stand des Kampfs, bei beiden an derselben Stelle genommen
struct State { u32 rng, mons; u16 hp[MONS_MAX]; };
static void Take(u32 mm, State &s) {
    memset(&s, 0, sizeof(s));
    s.rng = Crc32((const u8 *)(mm + 0x18), 16);
    static u16 v[MONS_MAX * 14];
    int n = 0, h = 0;
    for (int p = 0; p < 4; p++) {
        u32 party = mm + 0x428 + 4 + p * 0x1C;
        for (int i = 0; i < R8(party + 0x18) && i < 6 && h < MONS_MAX; i++) {
            u32 m = R32(party + i * 4);
            if (!m) continue;
            s.hp[h++] = R16(m + 0x10);
            v[n++] = R8(m + 0x19); v[n++] = R16(m + 0xC); v[n++] = R16(m + 0xE); v[n++] = R16(m + 0x10); v[n++] = R16(m + 0x12); v[n++] = R8(m + 0x18);
            for (int k = 0; k < MOVES; k++) { v[n++] = R16(m + 0x116 + k * 14); v[n++] = R8(m + 0x118 + k * 14); }
        }
    }
    s.mons = Crc32((const u8 *)v, n * 2);
}
static u32 Globals(u32 base) { return R32(base + OFF_GLOBALS); }
static u32 MainModule(u32 base, u32 setup) {                 // 0 = noch nicht eingerichtet
    u32 g = Globals(base);
    if (!Ok(g, 0x60)) return 0;
    u32 rng = R32(g + 0x54), mm = rng - 0x18;
    return Ok(rng, 0x20) && Ok(mm, 0x20) && R32(mm + 0x10) == setup ? mm : 0;
}
static u32 MoveOf(u32 mon, int i) { return ((F2)N.move)(R32(mon + 0xC), (u32)i) & 0xFFFF; }

} // namespace CoopMirror
extern "C" {
u32 g_coopTeachGo = 0;
__attribute__((naked, noinline)) u32 CoopTeachOrig(u32, u32 *, u32) {   // die ersten beiden Befehle des Originals, dann dahinter weiter
    asm volatile("push {r4-r8, lr}\n mov r4, r0\n ldr ip, =g_coopTeachGo\n ldr pc, [ip]\n .ltorg\n");
}
}
namespace CoopMirror {

// =============================================================================================
// Host: mitschicken
// =============================================================================================
static bool s_host = false, s_seedSent = false;
static u8   s_hostId = 0;
static u32  s_hostSetup = 0, s_hostBase = 0;
static u16  s_hostAt = 0;
static u32  s_mySeed[4];
static volatile bool s_seedUsed = true;

// Das Spiel wuerfelt den Startwert des Zufalls beim Einrichten des Kampfmoduls. Fuer unseren Kampf nehmen wir den, den der
// Gast schon hat. Der Zustand liegt im Hauptmodul bei +0x18, die Vorbereitung bei +0x10: nur dieser eine Aufruf ist gemeint.
static u32 RandomHook(u32 state) {
    u32 r = CoopRandomOrig(state);
    if (!s_seedUsed && s_host && Ok(state - 8) && R32(state - 8) == s_hostSetup) {
        memcpy((void *)state, s_mySeed, sizeof(s_mySeed));
        s_seedUsed = true;
    }
    return r;
}

static bool SendSide(u8 id, u8 side, u32 party, int &n) {
    static FightMon m;
    n = party ? R8(party + 0x18) : 0;
    if (n > 6) return false;
    for (int i = 0; i < n; i++) {
        memset(&m, 0, sizeof(m));
        m.id = id; m.side = side; m.index = (u8)i;
        ((F2)N.pkSave)(R32(R32(party + i * 4) + 0xC), (u32)m.poke);
        if (!SendBlob(B_MON, &m)) return false;
    }
    return true;
}

bool HostSend(u32 ev, const Team &team, const char *name) {
    s_host = false;
    CoopFight::SlowMode(false);
    u32 setup = s_ok && Ok(ev, EV_SIZE) ? R32(ev + 0x20) : 0;
    if (!Ok(setup, 0x218) || R8(setup + 0x49) != 3 || (R32(setup + 0xA8) & 0x200)) return false;    // 0x200: Himmelskampf
    u32 tr = R32(setup + 0x70), tr2 = R32(setup + 0x78), me = R32(setup + 0x5C);
    if (!Ok(tr, 0x38) || !Ok(tr2, 0x38) || !Ok(me, 0x178)) return false;
    static FightHead h;
    memset(&h, 0, sizeof(h));
    if (!++s_hostId) s_hostId = 1;
    h.id = s_hostId;
    h.hosts = R8(R32(setup + 0x4C) + 0x18); h.foes = R8(R32(setup + 0x50) + 0x18); h.foes2 = R8(R32(setup + 0x58) + 0x18);
    const u8 *index;
    h.pals = (u8)CoopFight::Pals(index);
    for (int i = 0; i < TEAM_MAX; i++) h.palIndex[i] = index[i];
    h.female = team.female;
    h.trainer[0] = (u16)R32(tr + 8); h.trainer[1] = (u16)R32(tr2 + 8);
    memcpy(h.situ, (const void *)(setup + 0x04), sizeof(h.situ));
    memcpy(h.enc, (const void *)(setup + 0x2C), sizeof(h.enc));
    memcpy(h.cond, (const void *)(setup + 0x8C), sizeof(h.cond));
    memcpy(h.ids, (const void *)(me + 8), 8);
    h.lang = R8(me + 8 + 0x2D);
    memcpy(h.name, (const void *)(me + 8 + 0x48), sizeof(h.name));
    for (int i = 0; name[i] && i < (int)sizeof(h.pal) - 1; i++) h.pal[i] = name[i];
    u32 cfg = R32(setup + 0x88);
    h.config = Ok(cfg, 8) ? R32(cfg + 4) & 15 : 0;
    int a, b, c;
    if (h.hosts + h.foes + h.foes2 + h.pals > MONS_MAX || !SendBlob(B_FIGHT, &h) || !SendSide(h.id, POS_HOST, R32(setup + 0x4C), a) ||
        !SendSide(h.id, POS_FOE1, R32(setup + 0x50), b) || !SendSide(h.id, POS_FOE2, R32(setup + 0x58), c)) {
        Log::Write("bild: Kampf passt nicht in die Warteschlange, ohne Kampfbild");
        return false;
    }
    s_hostSetup = setup; s_hostBase = 0; s_hostAt = 0; s_seedSent = false; s_host = true;
    CoopFight::SlowMode(true);
    if (s_early) {                                           // vom Spiel gewuerfelt, nur eben jetzt schon
        CoopRandomOrig((u32)s_mySeed);
        FightSeed s;
        s.id = s_hostId;
        memcpy(s.seed, s_mySeed, sizeof(s.seed));
        s_seedUsed = false;
        s_seedSent = SendBlob(B_SEED, &s);
        if (!s_seedSent) s_seedUsed = true;                  // dann wie frueher, wenn der Kampf geladen ist
    }
    Log::Write("bild: Kampf #%u geschickt (%d + %u gegen %d + %d, Trainer %u / %u)", (unsigned)h.id, a, (unsigned)h.pals, b, c,
               (unsigned)h.trainer[0], (unsigned)h.trainer[1]);
    return true;
}

static u32 RecordHook(u32 client, u32 *seq) {
    if (s_host && s_hostBase && R8(client + 0x90) == 0) {
        u32 at = 0, size = ((F2)(s_hostBase + OFF_PAYLOAD))(R32(client + 0x54), (u32)&at);
        static Record r;
        State s;
        memset(&r, 0, sizeof(r));
        Take(R32(client), s);
        r.id = s_hostId; r.at = s_hostAt;
        r.len = at && size > 1 && size - 1 <= (u32)RECORD_MAX ? (u8)(size - 1) : 0;
        memcpy(r.data, (const void *)(at + 1), r.len);
        r.rng = s.rng; r.mons = s.mons;
        memcpy(r.hp, s.hp, sizeof(r.hp));
        s_hostAt = (u16)(s_hostAt + r.len);
        bool ok = r.len && SendBlob(B_RECORD, &r);
        Log::Write("bild: Eingaben ab %u (%u Byte, %08lX %08lX) %s", (unsigned)r.at, (unsigned)r.len, (unsigned long)r.rng, (unsigned long)r.mons, ok ? "geschickt" : "FEHLER");
        if (!ok) s_host = false;                             // der Gast merkt die Luecke oder das Ende
    }
    return ((ClientFn)(s_hostBase + OFF_RECORD))(client, seq);
}

static u32 GuestTeach(u32 client, u32 *step, u32 mon);
static bool s_run = false;                                   // Gast: Kampfbild laeuft
static u32 TeachHook(u32 client, u32 *step, u32 mon) {
    // Pokemon des Mitspielers mit vier Attacken: im Kampf nicht fragen, bei beiden gleich. Er entscheidet danach wie bisher.
    if (R8(mon + 0x19) >= 6 && R8(mon + 0x19) < 12 && *step == (u32)TEACH_ASK && (s_run || CoopFight::Running())) { *step = TEACH_NEXT; return 0; }
    if (s_run) return GuestTeach(client, step, mon);
    if (!s_host) return CoopTeachOrig(client, step, mon);
    u32 before = *step, poke = R32(mon);
    u16 had[MOVES];
    if (before == 8) for (int i = 0; i < MOVES; i++) had[i] = (u16)MoveOf(poke, i);
    u32 r = CoopTeachOrig(client, step, mon);
    Taught t = { s_hostId, R8(mon + 0x19), 0xFF, 0, R16(Globals(s_hostBase) + 2) };
    if (before == 8 && *step == 9) { for (int i = 0; i < MOVES; i++) if (had[i] != t.move && MoveOf(poke, i) == t.move) t.slot = (u8)i; }
    else if (before == 12 && *step == 13) t.slot = MOVES;
    if (t.slot != 0xFF) {
        bool ok = SendBlob(B_TAUGHT, &t);
        Log::Write("bild: Pokemon %u, Attacke %u: Platz %u %s", (unsigned)t.mon, (unsigned)t.move, (unsigned)t.slot + 1, ok ? "geschickt" : "FEHLER");
    }
    return r;
}

bool HookTeach(u32 base) {
    if (R32(base + OFF_TEACH) == 0xE51FF004) return true;    // schon geschehen
    return GameAddr::Match(base + OFF_TEACH, kTeach, 4) && CoopFight::Jump(base + OFF_TEACH, (u32)TeachHook, g_coopTeachGo);
}
static bool Slot(u32 at, u32 old, u32 to) { return R32(at) == old && SafePatch::Code32(at, to) && R32(at) == to; }

void HostModule(u32 base) {
    if (!s_host) return;
    s_hostBase = base;                                       // vor dem Umhaengen: der Haken braucht es
    bool ok = GameAddr::Match(base + OFF_RECORD, kRecord, 4) && GameAddr::Match(base + OFF_PAYLOAD, kPayload, 4) && HookTeach(base) &&
              Slot(base + SLOT_RECORD, base + OFF_RECORD, (u32)RecordHook);
    if (!ok) s_host = false;
    Log::Write("bild: Aufzeichnung %s", ok ? "an" : "AUS");
}
void HostFrame() {
    static u32 checked = 0;
    if (!s_host || !s_hostBase || (s_seedSent && checked == s_hostId)) return;
    u32 mm = MainModule(s_hostBase, s_hostSetup);
    if (!mm) return;
    checked = s_hostId;
    if (s_seedSent) {
        bool ok = s_seedUsed && !memcmp((const void *)(mm + 0x28), s_mySeed, sizeof(s_mySeed));
        Log::Write("bild: Kampf geladen, Startwert %08lX %s", (unsigned long)R32(mm + 0x28), ok ? "wie geschickt" : "NICHT uebernommen");
        return;                                              // falls nicht: der erste Vergleich beim Gast merkt es
    }
    FightSeed s;
    s.id = s_hostId;
    memcpy(s.seed, (const void *)(mm + 0x28), sizeof(s.seed));
    s_seedSent = true;
    bool ok = SendBlob(B_SEED, &s);
    Log::Write("bild: Startwert %08lX %s", (unsigned long)R32(mm + 0x28), ok ? "geschickt" : "FEHLER");
}
void HostEnd() { s_host = false; s_seedUsed = true; s_hostBase = 0; CoopFight::SlowMode(false); }

// =============================================================================================
// Gast: denselben Kampf noch einmal rechnen
// =============================================================================================
static Mutex     s_m;
static bool      s_load = false;                             // Kampf angekuendigt, noch nicht gestartet
static FightHead s_head;
static u8        s_poke[4][6][POKE_SIZE];
static u32       s_got[4];                                   // je Seite ein Bit pro Pokemon
static u8        s_seed[16];
static bool      s_haveSeed = false, s_over = false, s_broken = false;
static u64       s_loadAt = 0;
static u8        s_rec[REC_MAX];                             // Eingaben bis jetzt
static u32       s_recLen = 0;
static const int RING = 32;
static struct Check { u32 rng, mons; u16 hp[MONS_MAX]; } s_check[RING];
static u32       s_nCheck = 0, s_checked = 0;
static Taught    s_taught[8];
static u32       s_nTaught = 0, s_usedTaught = 0;
static u32       s_ev = 0, s_base = 0;                       // Ereignis / Kampfmodul, wenn unsere Haken sitzen
static bool      s_done = false;
static volatile u32 s_waitAt = 0;                            // wann zuletzt auf den Host gewartet wurde
static u32       s_config[0x40 / 4];                          // Einstellungen fuer diesen Kampf
static u32       s_status[0x180 / 4];                        // "wer spielt": der Host. Muss den ganzen Kampf leben
static bool      s_told = false, s_sawAll = false;
static bool      s_menuOk = false;                           // Anzeige ist wie im gewoehnlichen Kampf aufgebaut
static enum { M_OFF, M_OPEN, M_SEND } s_menu = M_OFF;
static bool      s_menuEnd = false;                          // muss zu: der Host hat ohne uns weitergemacht
static u32       s_menuSeq = 0, s_menuAct = 0;

static u32 Now32() { return (u32)osGetTime(); }
static void Break(const char *why) { if (!s_broken) Log::Write("bild: endet: %s", why); s_broken = true; }

void OnBlob(u8 kind, const u8 *d) {
    Lock l(s_m);
    if (kind == B_FIGHT) {
        if (s_run || !s_ok) return;
        memcpy(&s_head, d, sizeof(s_head));
        memset(s_got, 0, sizeof(s_got));
        s_haveSeed = s_over = s_broken = false;
        s_recLen = s_nCheck = s_checked = s_nTaught = s_usedTaught = 0;
        s_load = true; s_loadAt = osGetTime();
        Log::Write("bild: Kampf #%u kommt", (unsigned)s_head.id);
        return;
    }
    if ((!s_load && !s_run) || d[0] != s_head.id) return;    // alle anderen beginnen mit der Kampfnummer
    if (kind == B_MON) {
        const FightMon &m = *(const FightMon *)d;
        if (m.side < 4 && m.index < 6) { memcpy(s_poke[m.side][m.index], m.poke, POKE_SIZE); s_got[m.side] |= 1u << m.index; }
    } else if (kind == B_SEED) {
        memcpy(s_seed, d + 1, sizeof(s_seed));
        s_haveSeed = true;
    } else if (kind == B_RECORD) {
        Record r;
        memcpy(&r, d, sizeof(r));
        if (r.at != s_recLen || !r.len || r.len > RECORD_MAX || s_recLen + r.len > REC_MAX || s_nCheck - s_checked >= (u32)RING) { Break("Luecke in den Eingaben"); return; }
        memcpy(s_rec + s_recLen, r.data, r.len);
        s_recLen += r.len;
        Check &c = s_check[s_nCheck++ % RING];
        c.rng = r.rng; c.mons = r.mons;
        memcpy(c.hp, r.hp, sizeof(c.hp));
    } else if (kind == B_TAUGHT) {
        if (s_nTaught - s_usedTaught >= 8) { Break("zu viele Attacken"); return; }
        memcpy(&s_taught[s_nTaught++ % 8], d, sizeof(Taught));
    }
}
void HostDone() { Lock l(s_m); s_over = true; if (s_load) { s_load = false; Log::Write("bild: Kampf vorbei, bevor das Bild da war"); } }
void Lost() { Lock l(s_m); s_over = true; s_load = false; }
bool Active() { return s_load || s_run; }
bool Playing() { return s_ev != 0; }
bool IsEvent(u32 ev) { return s_ev && ev == s_ev; }
bool Behind() {
    if (s_broken || s_over) return false;
    if (s_load) return osGetTime() - s_loadAt < 25000;
    return s_run && Now32() - s_waitAt > 200;
}

bool WantStart(u64 now) {
    Lock l(s_m);
    if (!s_load) return false;
    if (now - s_loadAt > 30000) { s_load = false; Log::Write("bild: Kampf kam nicht vollstaendig an oder du standest nicht frei"); return false; }
    return s_haveSeed && s_got[POS_HOST] == (1u << s_head.hosts) - 1 && s_got[POS_FOE1] == (1u << s_head.foes) - 1 && s_got[POS_FOE2] == (1u << s_head.foes2) - 1;
}

static u32 Make(u32 size, u32 ctor, u32 heap) { u32 p = ((F2)N.make)(size, heap); return p ? ((F2)ctor)(p, heap) : 0; }
static void Drop(u32 party) { if (party) { ((F1)N.partyFree)(party); ((F1)N.free)(party); } }
static bool Fill(u32 setup, int side, int n, u32 heap, const Team *own) {    // Team eines Teilnehmers durch die Daten des Hosts ersetzen
    u32 p = Make(0x1C, N.partyNew, heap);
    if (!p) return false;
    for (int i = 0; i < n; i++) ((F2)N.pkLoad)(R32(R32(p + i * 4) + 0xC), (u32)(own ? own->poke[s_head.palIndex[i]] : s_poke[side][i]));
    W8(p + 0x18, (u8)n);
    W8(p + 0x19, 0);
    Drop(R32(setup + 0x4C + side * 4));
    W32(setup + 0x4C + side * 4, p);
    return true;
}

static bool Prepare(u32 ev, u32 gs, u32 heap, const Team &own) {
    const FightHead &h = s_head;
    u32 setup = ev + EV_SETUP, gm = R32(gs + 0x1C);
    memcpy((void *)(ev + EV_SITU), h.situ, sizeof(h.situ));
    ((F6)fSetupNew)(setup, gs, h.trainer[0], ev + EV_SITU, 1, heap);         // wie ein gewoehnlicher Trainerkampf, Regel Doppel
    W32(ev + 0x20, setup);
    W8(ev + 0x28, 1);                                        // Vorbereitung gehoert dem Ereignis
    W32(ev + 0x1C, 2 | 0x10);                                // ohne Einblendung des Trainers, aber mit seiner Musik
    u32 tr = R32(setup + 0x70);
    if (!tr) return false;
    memcpy((void *)(setup + 0x2C), h.enc, sizeof(h.enc));
    memcpy((void *)(setup + 0x8C), h.cond, sizeof(h.cond));
    // zweiter Gegner
    u32 tr2 = Make(0x38, N.trNew, heap), foe2 = Make(0x1C, N.partyNew, heap);
    W32(setup + 0x78, tr2);
    W32(setup + 0x58, foe2);
    if (!tr2 || !foe2) return false;
    ((F6)N.trLoad)(setup, gm, 3, foe2, h.trainer[1], heap);
    if (h.trainer[1] == h.trainer[0]) { W32(tr2 + 0x20, R32(tr + 0x20)); W32(tr2 + 0x24, R32(tr + 0x24)); }
    W8(tr2 + 0x17, 0);
    // der Gast selbst, so wie ihn der Host sieht
    u32 pal = Make(0x38, N.trNew, heap);
    W32(setup + 0x74, pal);
    if (!pal) return false;
    ((F3)N.trClass)(pal, heap, h.female ? 0x80 : 0x7F);
    W32(pal + 0xC, 0x87);
    W8(pal + 0x17, 0);
    s_head.pal[sizeof(h.pal) - 1] = 0;
    CoopFight::PutName(R32(pal + 0x28), h.pal);
    if (!Fill(setup, POS_HOST, h.hosts, heap, nullptr) || !Fill(setup, POS_FOE1, h.foes, heap, nullptr) ||
        !Fill(setup, POS_GUEST, h.pals, heap, &own) || !Fill(setup, POS_FOE2, h.foes2, heap, nullptr)) return false;
    // wer der Host ist
    u32 me = R32(setup + 0x5C);
    if (!Ok(me, 0x178)) return false;
    memset(s_status, 0, sizeof(s_status));
    memcpy(s_status, (const void *)me, 0x178);
    u8 *st = (u8 *)s_status + 8;
    memcpy(st, h.ids, 8);
    st[0x2D] = h.lang;
    memcpy(st + 0x48, h.name, sizeof(h.name));
    W32(setup + 0x5C, (u32)s_status);
    W32(setup + 0x84, 0);                                    // Pokedex: hier wird nichts eingetragen
    W32(setup + 0xB8, 0);                                    // O-Kraefte des Gastes gelten beim Host nicht
    u32 cfg = R32(setup + 0x88);
    if (Ok(cfg, sizeof(s_config))) {                         // eigene Einstellungen, nur Tempo und Kampfstil wie beim Host
        memcpy(s_config, (const void *)cfg, sizeof(s_config));
        s_config[1] = (s_config[1] & ~15u) | (h.config & 15);
        W32(setup + 0x88, (u32)s_config);
    }
    // Wiedergabe: Aufzeichnung (leer, waechst mit) und Startwert
    u32 rec = ((F2)N.make)(REC_MAX, heap);
    if (!rec) return false;
    memset((void *)rec, 0, REC_MAX);
    W32(setup + 0x120, rec);
    W32(setup + 0x124, 0);
    memcpy((void *)(setup + 0x128), s_seed, sizeof(s_seed));
    W8(setup, 1); W8(setup + 1, 1);
    W8(setup + 0x48, 0); W8(setup + 0x49, 3); W8(setup + 0x4A, 0); W8(setup + 0x4B, 1);
    return true;
}

bool Start(u32 gs, const Team &own) {
    { Lock l(s_m); if (!s_load) return false; s_load = false; }
    const FightHead &h = s_head;
    if (!h.hosts || !h.foes || !h.foes2 || !h.pals || h.hosts > 6 || h.foes > 6 || h.foes2 > 6 || h.pals > TEAM_MAX) { Break("Kampfdaten unbrauchbar"); return false; }
    for (int i = 0; i < h.pals; i++) if (h.palIndex[i] >= own.count) { Break("Team passt nicht"); return false; }
    u32 heap = ((F1)N.heap)(8), ev = ((F2)N.make)(EV_SIZE, heap);
    if (!ev) { Break("kein Speicher"); return false; }
    memset((void *)ev, 0, EV_SIZE);
    ((F2)fCallNew)(ev, heap);
    if (!Prepare(ev, gs, heap, own)) {
        ((F1)fSetupFree)(ev + EV_SETUP);
        ((F1)N.free)(ev);
        Break("Kampf liess sich nicht vorbereiten");
        return false;
    }
    s_base = 0; s_done = false; s_told = false; s_sawAll = false; s_menuOk = false; s_menu = M_OFF; s_waitAt = 0;
    s_ev = ev; s_run = true;
    ((F2)N.push)(R32(gs + 0x18), ev);
    Log::Write("bild: Kampf #%u startet (Trainer %u / %u, %u + %u gegen %u + %u)", (unsigned)h.id, (unsigned)h.trainer[0], (unsigned)h.trainer[1],
               (unsigned)h.hosts, (unsigned)h.pals, (unsigned)h.foes, (unsigned)h.foes2);
    return true;
}

bool Watching() { return s_run; }
bool HasMenu() { return s_run && s_base && s_menuOk && !s_broken && !s_over; }
bool KeysOurs() { return Playing() && s_menu != M_OPEN; }
bool SawAll() { bool r = s_sawAll; s_sawAll = false; return r; }   // gilt fuer genau ein Ergebnis

static bool GiveUp() { return s_broken || s_over || !FighterHere(); }

// Naechste Eingabe eines Teilnehmers. Ist sie noch nicht da, warten wir (0 = naechstes Bild wieder); das Spiel haette sonst
// "Aufzeichnung zu Ende" gemeldet. Genau das lassen wir es tun, wenn nichts mehr kommt.
//
// Teilnehmer 2 ist der Gast selbst: solange seine Eingabe noch fehlt, bekommt er das echte Kampfmenue. Die Anzeige gehoert in
// einer Wiedergabe Teilnehmer 0. Sie fragt immer ueber +0x10, wessen Team sie zeigen soll, und wird so lange ausgeliehen. Die
// Rechnung steht in dieser Zeit still (sie wartet auf genau diese Eingabe). Was er waehlt, geht an den Host; gespielt wird erst,
// was dann in der Aufzeichnung steht.
static bool Menu(u32 client, int kind, bool end) {           // true = noch beschaeftigt oder wartet auf den Host
    u32 mm = R32(client), view = R32(mm + 0x14);
    if (s_menu == M_OFF) {
        if (end || kind > 2 || !Ok(view, 0x20)) return false;
        s_menu = M_OPEN; s_menuSeq = 0; s_menuEnd = false; s_menuAct = 0;
        for (int i = 0; i < 4; i++) W32(client + 0xF4 + i * 4, 0);
        W32(view + 0x10, client);
        W8(mm + 0x815, 2);
        CoopKeys::Pulse(false);
    }
    if (s_menu == M_OPEN) {
        if (end) {                                           // wie eine abgelaufene Bedenkzeit im Kampf gegen andere Spieler
            if (!s_menuEnd) Log::Write("bild: Menue wird geschlossen");
            s_menuEnd = true;
            *(volatile u16 *)(client + 0xB4) = 1;
            W8(client + 0x96, 1);
        }
        W32(client + 0xC8, view);
        u32 r = ((ClientFn)(s_base + OFF_MENU[kind]))(client, &s_menuSeq);
        W32(client + 0xC8, 0);
        if (!r) return true;
        s_menuAct = R32(client + 0xF4);
        u32 what = s_menuAct & 0xF;
        if (s_menuEnd || !(kind ? what == ACT_SWAP : what == ACT_FIGHT || what == ACT_ITEM || what == ACT_SWAP)) s_menuAct = 0;
        if (s_menuEnd) { *(volatile u16 *)(client + 0xB4) = 0; W8(client + 0x96, 0); }
        s_menu = M_SEND;
        Log::Write("bild: im Menue gewaehlt: %08lX", (unsigned long)s_menuAct);
    }
    if (!end) {
        if (s_menuAct && SendAction(s_menuAct, kind != 0)) { Log::Write("bild: Auswahl geschickt"); s_menuAct = 0; }
        s_waitAt = Now32();
        return true;
    }
    W32(view + 0x10, R32(mm + 0x828));
    W8(mm + 0x815, 0);
    s_menu = M_OFF;
    CoopKeys::Pulse(true);
    return false;
}

// Eigenes Item wurde eingesetzt: aus dem eigenen Beutel nehmen (im Wiedergabe-Modus laesst das Spiel das aus)
static void UseItem(u32 mm, u16 item) {
    u32 info = R32(Globals(s_base) + 0x5C), bag = R32(R32(mm + 0x10) + 0x80);
    if (!item || ((F3)N.itemInfo)(info, item, 0x12) == 1) return;                // wird nicht verbraucht
    ((u32 (*)(u32, u32, u32, u32))fBagSub)(bag, item, 1, R32(mm));
    Log::Write("bild: Item %u verbraucht", (unsigned)item);
}

static u32 Replay(u32 client, u32 *seq, int kind) {
    ClientFn orig = (ClientFn)(s_base + OFF_REPLAY);
    if (!s_run || *seq != 0 || (R8(client + 0x9F) & 0xA0)) return orig(client, seq);
    u32 rd = R32(client + 0x1C), who = R8(client + 0x90);
    {
        Lock l(s_m);
        u32 have = R32(rd + 4) & 0x7FFFFFFF;
        if (have < s_recLen) {
            memcpy((void *)(R32(rd) + have), s_rec + have, s_recLen - have);
            W32(rd + 4, s_recLen | (R32(rd + 4) & 0x80000000));
        }
    }
    bool ready = !s_broken && RecordReady((const u8 *)R32(rd), R32(rd + 8 + who * 4), R32(rd + 4) & 0x7FFFFFFF, (u8)who);
    if (who == 2 && s_menuOk && Menu(client, kind, ready || GiveUp())) return 0;
    if (ready) {
        u32 r = orig(client, seq);
        u32 act = who == 2 && !kind && R32(client + 0xAC) >= 4 ? R32(R32(client + 0xA8)) : 0;
        if ((act & 0xF) == ACT_ITEM) UseItem(R32(client), ActItem(act));
        return r;
    }
    if (!GiveUp()) { s_waitAt = Now32(); return 0; }
    if (!(R32(rd + 4) >> 31)) Log::Write("bild: keine weiteren Eingaben (%s)", s_broken ? "abgewichen" : s_over ? "beim Host vorbei" : "Mitspieler weg");
    W32(rd + 4, R32(rd + 4) | 0x80000000);                   // Zeichen des Spiels fuer "hier ist Schluss"
    return orig(client, seq);
}

template <int K> static u32 ReplayHook(u32 client, u32 *seq) { return Replay(client, seq, K); }
static u32 (*const kReplayHook[4])(u32, u32 *) = { ReplayHook<0>, ReplayHook<1>, ReplayHook<2>, ReplayHook<3> };
static u32 NotReplay(u32) { return 0; }

// Dieselbe Stelle, an der der Host seinen Stand geschickt hat: vergleichen
static u32 CompareHook(u32 client, u32 *) {
    if (!s_run || R8(client + 0x90) != 0 || s_broken) return 1;
    static State mine;
    Check c;
    bool end = GiveUp();                                     // nicht unter der Sperre: fragt die Mitspielerliste
    {
        Lock l(s_m);
        if (s_checked >= s_nCheck) return end ? 1 : 0;       // 0: der Host ist noch nicht so weit
        c = s_check[s_checked % RING];
        s_checked++;
    }
    Take(R32(client), mine);
    bool same = mine.rng == c.rng && mine.mons == c.mons;
    Log::Write("bild: Runde %lu %s (%08lX %08lX)", (unsigned long)s_checked, same ? "gleich" : "ANDERS", (unsigned long)mine.rng, (unsigned long)mine.mons);
    if (same) return 1;
    Log::Write("bild: Host %08lX %08lX", (unsigned long)c.rng, (unsigned long)c.mons);
    for (int i = 0; i < MONS_MAX; i++) if (mine.hp[i] || c.hp[i]) Log::Write("bild: KP %d: hier %u, Host %u", i, (unsigned)mine.hp[i], (unsigned)c.hp[i]);
    Break("die Kaempfe weichen ab");
    return 1;
}

// Will eine Attacke lernen, aber alle Plaetze sind voll: nicht fragen, sondern uebernehmen, was der Host entschieden hat
static u32 GuestTeach(u32 client, u32 *step, u32 mon) {
    if (*step != (u32)TEACH_ASK) return CoopTeachOrig(client, step, mon);
    Taught t;
    bool end = GiveUp();
    {
        Lock l(s_m);
        if (s_usedTaught >= s_nTaught) {
            if (end) *step = TEACH_NEXT;
            return 0;
        }
        t = s_taught[s_usedTaught++ % 8];
    }
    if (t.mon != R8(mon + 0x19) || t.move != R16(Globals(s_base) + 2)) { Break("andere Attacke"); *step = TEACH_NEXT; return 0; }
    if (t.slot < MOVES) ((F3)N.setMove)(R32(mon), t.slot, t.move);
    *step = t.slot < MOVES ? TEACH_DONE : TEACH_NEXT;
    Log::Write("bild: Attacke %u: Platz %u wie beim Host", (unsigned)t.move, (unsigned)t.slot + 1);
    return 0;
}

static void HookGuest(bool early) {
    if (!s_run || s_done || s_base || s_told) return;
    u32 base = CoopFight::BattleModule();
    if (!base || !Ok(base + OFF_REPLAY, 0x10) || R32(base + OFF_REPLAY) != kReplay[0]) return;
    u32 first = R32(base + SLOT_REPLAY[0]);
    if (first != base + OFF_REPLAY) return;                  // wird gerade noch eingerichtet
    bool ok = GameAddr::Match(base + OFF_REPLAY, kReplay, 4) && HookTeach(base) && CoopFight::HookLiveExp(base);
    s_base = base;
    for (int i = 0; i < 4; i++) ok = ok && Slot(base + SLOT_REPLAY[i], base + OFF_REPLAY - (i ? 4 : 0), (u32)kReplayHook[i]);
    ok = ok && Slot(base + SLOT_RECORD_REPLAY, 0, (u32)CompareHook);
    if (!ok) { s_told = true; Break("Kampfmodul passt nicht"); }
    // Echtes Menue: nur, wenn die Anzeige noch nicht aufgebaut ist. Keine Wiedergabe-Leiste, und fuer die Anzeige ein gewoehnlicher Kampf
    static const u32 kMenu[3][2] = { { 0xE92D4070, 0xE1A04000 }, { 0xE3A02000, 0xE1A00000 }, { 0xE3A02001, 0xEA019026 } };
    // Meist finden wir das Modul schon, bevor es etwas eingerichtet hat. Zu spaet ist es erst, wenn die Anzeige (+0x14) steht.
    u32 mm = MainModule(base, s_ev + EV_SETUP);
    if (!early) early = !mm || !R32(mm + 0x14);
    bool menu = ok && early && R32(base + OFF_BAR - 8) == 0xE5D0004B && R32(base + OFF_BAR) == 0x1A000005;
    for (int i = 0; i < 3; i++) menu = menu && R32(base + OFF_MENU[i]) == kMenu[i][0] && R32(base + OFF_MENU[i] + 4) == kMenu[i][1];
    s_menuOk = menu && Slot(base + SLOT_ISREPLAY, base + OFF_ISREPLAY, (u32)NotReplay) && SafePatch::Code32(base + OFF_BAR, 0xEA000005);
    s_menu = M_OFF;
    Log::Write("bild: echtes Kampfmenue %s", s_menuOk ? "an" : early ? "AUS" : "AUS (zu spaet)");
    CoopKeys::Pulse(true);
    Log::Write("bild: Kampfmodul %s", !mm ? "noch leer" : R32(mm + 0x14) ? "mit Anzeige" : "ohne Anzeige");
    Log::Write("bild: Wiedergabe %s", ok ? "haengt am Host" : "AUS");
}

void GuestFrame() { HookGuest(false); }
// Erste Frage des Kampfmoduls nach unseren Einstellungen: es ist da, hat aber noch nichts aufgebaut. Sonst wie das Original.
static u32 AnimHook(u32 config) {
    if (s_run && config == (u32)s_config) HookGuest(true);
    return R32(config + 4) >> 3 & 1;
}

bool Finish(u32 ev, u32 gs) {
    u32 state = R32(ev + 0x18);
    if (state != 3 && state != 4) return false;              // 3: der Kampf ist gerade zu Ende
    // Wie das Spiel in Zustand 5, aber ohne Auswertung (Geld, Trainer-Schalter, Niederlage) und ohne Entwicklung
    ((F1)fAfterBattle)(R32(gs + 0x14));
    ((F1)fSetupFree)(ev + EV_SETUP);
    W8(ev + 0x28, 0);
    W32(ev + 0x18, 6);                                       // Karte wieder einblenden, Musik zurueck
    s_done = true; s_base = 0; s_menuOk = false; s_menu = M_OFF;
    s_sawAll = !s_broken && s_checked && s_checked == s_nCheck;
    CoopKeys::Pulse(false);
    Log::Write("bild: Kampf zu Ende (%lu Runden verglichen%s)", (unsigned long)s_checked, s_broken ? ", abgebrochen" : "");
    return true;
}
void After(u32 ev, bool gone) {
    if (!gone || ev != s_ev) return;
    Lock l(s_m);
    s_ev = 0; s_run = false;
    Log::Write("bild: wieder auf der Karte");
}

} // namespace CoopMirror
