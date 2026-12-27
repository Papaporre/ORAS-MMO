#include "Coop.hpp"
#include "CoopLogic.hpp"
#include "App.hpp"
#include "GameHook.hpp"
#include "GameAddr.hpp"
#include "GameState.hpp"
#include "Log.hpp"
#include "Players.hpp"
#include "TownMap.hpp"
#include <cmath>
#include <cstdio>
#include <cstring>

using namespace CTRPluginFramework;

void UiSendSimple(u8 type, u8 anim, u8 btype, const char *msg);   // main.cpp
void UiSendAt(u8 type, u8 anim, u8 btype, const char *msg, u16 zone, float x, float y, float z, u8 facing);

namespace Coop {

static const u32  FN_BATTLE_UPDATE = 0x003DAF30;    // EventBattleCall::Update(this, GameSystem*)
static const u8   COOP_BTYPE = 3;                  // EVENT_*: 1 Kampf / 2 Tausch / 3 Koop-Trainerkampf
static const char MAGIC[] = "KOOP1";
#ifndef KOOP_BUILD
#define KOOP_BUILD lokal
#endif
#define KOOP_STR2(x) #x
#define KOOP_STR(x) KOOP_STR2(x)
static const char BUILD[] = KOOP_STR(KOOP_BUILD);  // dieselbe Nummer wie im Launcher
static const size_t MAGIC_LEN = 5;                 // danach darf ein Zeichen mit dem eigenen Zustand folgen
static const u8   ACK_BTYPE = 4;                   // EVENT_RESP: "Frage ist angekommen" + Zustand
static const u8   HERE_BTYPE = 5;                  // EVENT_RESP: "ich bin bei dir"
static const u8   STEP_BTYPE = 6;                  // EVENT_RESP: Stand des Teleports (ein Buchstabe), fuer Anzeige und Log des Hosts
enum Step : char { STEP_READY = 'r', STEP_GOING = 'g', STEP_STILL = 't', STEP_LOST = 'x', STEP_NOSPOT = 'n', STEP_NOWARP = 'v' };
enum { ACK_HOOK = 1, ACK_CANJOIN = 2, ACK_WARP = 4 };

static Mutex s_mutex;
static Logic s_logic;
static Hook  s_hook;
static bool  s_on = false;
static volatile bool s_canJoin = false;
static char  s_partnerName[16] = "", s_fromName[16] = "";
static char  s_toast[48] = "", s_toast2[48] = "";
static u64   s_toastAt = 0;
static u64   s_waitFrom = 0, s_ackAt = 0;         // Host: wartet seit / letzte Bestaetigung des Partners
static u8    s_ack = 0;
static char  s_step = 0, s_otherBuild[8] = "";

// ---- Teleport. Native MapChange des Spiels: legt EventMapChangeDefault an, dasselbe Ereignis wie bei Tueren.
static const u32 FN_MAP_CHANGE = 0x003D5EC8;       // (GS*, u16 zone, vec3*, u8 dir, 0, 0, 0, 1, 0, 1) -> Ereignis
typedef void *(*MapChangeFn)(u32 gs, u32 zone, const float *pos, u32 dir, u32 a, u32 b, u32 c, u32 d, u32 e, u32 f);
struct Spot { bool ok; u16 zone; float x, y, z; u8 dir; };
enum Trip : u8 { T_NONE, T_READY, T_GOING };       // bereit = wartet, bis der Spieler frei steht
static Spot  s_hostSpot = {}, s_target = {}, s_home = {};
static Trip  s_trip = T_NONE;
static u32   s_mapChange = 0;                      // gefundene Adresse (Omega Rubin liegt 8 Bytes weiter hinten)
static bool  s_tripHome = false, s_warpOk = false;
static u64   s_tripAt = 0;
// Als Gast beim Host: Trainer in der Naehe entdecken einen nicht (sonst zieht der eigene, noch unbesiegte Trainer den
// Gast sofort in einen Kampf). Endet mit dem Rueckweg, beim Verlassen der Karte oder HIDE_DIST vom Ankunftsort entfernt.
static const u32   FN_IS_TRAINER = 0x004DC19C;     // bool(MM*): nur vom Blickfeld-Test benutzt (DllField 0x210D8)
static const float HIDE_DIST = 10 * 18.f;
static Hook  s_eyeHook;
static volatile bool s_hide = false;
static bool  s_eyeOn = false;
static u8    s_tripHost = 0;

static Spot Here() {
    Game::LocalState st = Game::Snapshot();
    Spot s = { st.valid, st.zone, st.x, st.y, st.z, (u8)(st.facing8 & 7) };
    return s;
}
static bool OnFoot(const Game::LocalState &st) { return st.ride == 0 && st.moveState <= MOVE_RUN; }

static void Toast(const char *fmt, const char *name, const char *second = "") {
    snprintf(s_toast2, sizeof(s_toast2), "%s", second);
    char t[64];
    snprintf(t, sizeof(t), fmt, name);
    App::AsciiFold(t, s_toast, sizeof(s_toast));
    s_toastAt = osGetTime();
}

static void Post(const Out &o) {
    if (o.what == SEND_ASK) {                               // mit meinem Ort; '+' = dorthin geht der Teleport
        Game::LocalState st = Game::Snapshot();
        Spot s = Here();
        char m[8];
        snprintf(m, sizeof(m), "%s%c", MAGIC, s.ok && OnFoot(st) && !TownMap::IsWaterZone(s.zone) ? '+' : '-');
        UiSendAt(MMO_PKT_EVENT_REQ, o.to, COOP_BTYPE, m, s.zone, s.x, s.y, s.z, s.dir);
    }
    else if (o.what == SEND_YES) UiSendSimple(MMO_PKT_EVENT_RESP, o.to, 1, MAGIC);
    else if (o.what == SEND_NO)  UiSendSimple(MMO_PKT_EVENT_RESP, o.to, 2, MAGIC);
    else if (o.what == SEND_END) UiSendSimple(MMO_PKT_EVENT_END, o.to, COOP_BTYPE, MAGIC);
}

// Der Mitspieler, auf den gewartet wird: solange er da ist derselbe, sonst der erste im Raum
static u8 FindPartner(u8 keep, char *name, size_t cap) {
    if (!App::IsConnected()) return 0;
    if (keep && MMO::g_players.GetName(keep, name, cap)) return keep;
    for (u8 id = 1; id <= MAX_MMO_PLAYERS; id++)
        if (id != App::MyId() && MMO::g_players.GetName(id, name, cap)) return id;
    return 0;
}

static void Tell(u8 to, char step) {
    char m[8];
    snprintf(m, sizeof(m), "%s%c", MAGIC, step);
    if (to) UiSendSimple(MMO_PKT_EVENT_RESP, to, STEP_BTYPE, m);
}
static const char *StepText(char c) {
    switch (c) {
        case STEP_READY:  return "bereit, wartet auf Stillstand";
        case STEP_GOING:  return "Kartenwechsel gestartet";
        case STEP_STILL:  return "abgebrochen: stand 20 s nicht frei";
        case STEP_LOST:   return "Kartenwechsel ohne Ankunft";
        case STEP_NOSPOT: return "kein Teleport: Ort des Hosts geht nicht";
        case STEP_NOWARP: return "kein Teleport: Spielversion passt nicht";
        default:          return "?";
    }
}

// Mit Lock aufrufen
static void EndTrip() { s_trip = T_NONE; }
static void Arrive(u64 now, u8 &tell) {
    if (!s_tripHome) { s_logic.Arrived(now); tell = s_tripHost; Toast(s_eyeOn ? "Du bist da! Trainer sehen dich hier nicht" : "Du bist da!", "", "L lange halten: zurueck"); }
    else { s_home.ok = false; s_hide = false; Toast("Wieder zurueck", ""); }
    Log::Write("koop: Teleport angekommen (%lu ms)", (unsigned long)(now - s_tripAt));
    EndTrip();
}

bool GameFrame(bool free, u16 zone, u64 now) {
    u8 tell = 0, stepTo = 0;
    char step = 0;
    bool warp = false;
    {
        Lock l(s_mutex);
        if (s_hide && s_trip == T_NONE && free) {
            Spot h = Here();
            if (h.ok && (h.zone != s_target.zone || std::fabs(h.x - s_target.x) + std::fabs(h.y - s_target.y) > HIDE_DIST)) {
                s_hide = false;
                Log::Write("koop: Trainer sehen dich wieder");
            }
        }
        if (s_trip == T_READY) {
            static int still = 0;
            Game::LocalState st = Game::Snapshot();
            still = free && st.valid && OnFoot(st) && st.moveState == MOVE_IDLE ? still + 1 : 0;
            if (still >= 5) { still = 0; warp = true; }
            else if (now - s_tripAt > 20000) { Toast("Teleport abgebrochen", ""); step = STEP_STILL; stepTo = s_tripHost; EndTrip(); }
        } else if (s_trip == T_GOING) {
            if (free && zone != 0xFFFF && now - s_tripAt > 1200) Arrive(now, tell);
            else if (now - s_tripAt > 20000) { Log::Write("koop: Teleport ohne Ankunft (Zone %u)", (unsigned)zone); step = STEP_LOST; stepTo = s_tripHost; EndTrip(); }
        }
    }
    if (tell) UiSendSimple(MMO_PKT_EVENT_RESP, tell, HERE_BTYPE, MAGIC);
    if (step) { Tell(stepTo, step); Log::Write("koop: %s", StepText(step)); }
    return warp;
}

void Warp(u32 gs) {
    Spot t;
    {
        Lock l(s_mutex);
        t = s_target;
        if (!s_tripHome) { s_home = Here(); s_hide = true; }
        s_trip = T_GOING;
        s_tripAt = osGetTime();
    }
    if (!s_tripHome) Tell(s_tripHost, STEP_GOING);
    float pos[3] = { t.x, t.z, t.y };                      // Spiel: x, Hoehe, y
    Log::Write("koop: Teleport nach Zone %u (%.1f, %.1f, %.1f) Richtung %u", (unsigned)t.zone, (double)t.x, (double)t.y, (double)t.z, (unsigned)t.dir);
    void *ev = ((MapChangeFn)s_mapChange)(gs, t.zone, pos, t.dir, 0, 0, 0, 1, 0, 1);
    Log::Write("koop: Ereignis angelegt %08lX", (unsigned long)(u32)ev);
}

static bool TrainerBattleNotStarted(u32 ev) {
    if ((ev & 3) || !Process::CheckAddress(ev, MEMPERM_READ) || !Process::CheckAddress(ev + 0x20, MEMPERM_READ)) return false;
    if (*(volatile u32 *)(ev + 0x18) != 0) return false;                       // Zustand: schon begonnen
    u32 setup = *(volatile u32 *)(ev + 0x20);
    return setup && Process::CheckAddress(setup, MEMPERM_READ) && *(volatile u8 *)setup == 1;   // 0 wild, 1 Trainer
}

static u32 IsTrainerHook(u32 mm) {
    if (s_hide) return 0;
    return HookContext::GetCurrent().OriginalFunction<u32>(mm);
}

static u32 BattleUpdateHook(u32 ev, u32 gs) {
    if (TrainerBattleNotStarted(ev)) {
        char name[16] = "";
        u8 keep, tell = 0;
        {
            Lock l(s_mutex);
            // Der Trainer hat uns gleich bei der Ankunft gesehen: auch das ist angekommen
            if (s_trip == T_GOING) Arrive(osGetTime(), tell);
            keep = s_logic.HostState() != Logic::H_IDLE ? s_logic.Partner() : 0;
        }
        if (tell) UiSendSimple(MMO_PKT_EVENT_RESP, tell, HERE_BTYPE, MAGIC);
        u8 partner = FindPartner(keep, name, sizeof(name));
        Out o;
        bool hold, begin;
        {
            Lock l(s_mutex);
            begin = s_logic.HostState() == Logic::H_IDLE;
            hold = s_logic.Hold(partner, osGetTime(), o);
            if (hold && begin) { s_waitFrom = osGetTime(); s_ackAt = 0; s_ack = 0; s_step = 0; s_otherBuild[0] = 0; }
            if (hold) App::AsciiFold(name, s_partnerName, sizeof(s_partnerName));
        }
        if (hold && begin) Log::Write("koop: Trainerkampf haelt an, frage J%u", (unsigned)partner);
        if (!hold) Log::Write("koop: Trainerkampf laeuft (Partner J%u)", (unsigned)partner);
        Post(o);
        if (hold) return 0;
    }
    return HookContext::GetCurrent().OriginalFunction<u32>(ev, gs);
}

bool Install() {
    Log::Write("koop: Plugin mit Koop-Kaempfen, Schritt 2 (Teleport), Bau %s", BUILD);
    if (!GameHook::Active()) { Log::Write("koop: aus, Spielversion passt nicht"); return false; }   // nichts anfassen
    static const u32 kHead[4] = { 0xE92D41F0, 0xE1A04000, 0xE1A05001, 0xE5900018 };   // push / mov / mov / ldr [r0,#0x18]
    u32 at = GameAddr::Find(FN_BATTLE_UPDATE, kHead, 4);
    if (!at) { Log::Write("koop: Code passt nicht, aus"); return false; }
    s_hook.InitializeForMitm(at, (u32)BattleUpdateHook);
    HookResult r = s_hook.Enable();
    s_on = r == HookResult::Success;
    Log::Write("koop: Haken an EventBattleCall 0x%08lX %s (%d)", (unsigned long)at, s_on ? "ok" : "fehlgeschlagen", (int)r);
    static const u32 kMap[4] = { 0xE92D4070, 0xE1A04000, 0xE1A05001, 0xED2D8B08 };   // push / mov / mov / vpush {d8-d11}
    s_mapChange = GameAddr::Find(FN_MAP_CHANGE, kMap, 4);
    s_warpOk = s_on && s_mapChange != 0;
    Log::Write("koop: Teleport %s (0x%08lX)", s_warpOk ? "bereit" : "aus", (unsigned long)s_mapChange);
    static const u32 kEye[4] = { 0xE1D011B4, 0xE3510002, 0x13510014, 0x0A00001B };   // ldrh r1,[r0,#0x14] / cmp #2 / cmpne #0x14 / beq
    u32 eye = s_warpOk ? GameAddr::Find(FN_IS_TRAINER, kEye, 4) : 0;
    if (eye) {
        s_eyeHook.InitializeForMitm(eye, (u32)IsTrainerHook);
        s_eyeOn = s_eyeHook.Enable() == HookResult::Success;
    }
    Log::Write("koop: Trainer-Blickfeld %s (0x%08lX)", s_eyeOn ? "ok" : "aus", (unsigned long)eye);
    return s_on;
}

bool OnPacket(const PlayerPacket &p, const char *name, u64 now) {
    if (p.type != MMO_PKT_EVENT_REQ && p.type != MMO_PKT_EVENT_RESP && p.type != MMO_PKT_EVENT_END) return false;
    if (memcmp(p.msg, MAGIC, MAGIC_LEN) != 0) return false;
    if (p.anim != App::MyId()) return true;                // Koop-Paket, aber nicht fuer mich
    u8 id = p.player_id;
    if (p.type == MMO_PKT_EVENT_REQ) {                     // dem Host sofort sagen, dass die Frage ankam
        char m[20];
        snprintf(m, sizeof(m), "%s%c%s", MAGIC, 'A' + (s_on ? ACK_HOOK : 0) + (s_canJoin ? ACK_CANJOIN : 0) + (s_warpOk ? ACK_WARP : 0), BUILD);
        UiSendSimple(MMO_PKT_EVENT_RESP, id, ACK_BTYPE, m);
    }
    Lock l(s_mutex);
    if (p.type == MMO_PKT_EVENT_REQ) {
        Spot h = { p.msg[MAGIC_LEN] == '+' && std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z) &&
                   std::fabs(p.x) < 60000.f && std::fabs(p.y) < 60000.f && std::fabs(p.z) < 60000.f && Proto::ZoneOf(p.map_id) < 536,
                   Proto::ZoneOf(p.map_id), p.x, p.y, p.z, (u8)(p.facing & 7) };
        if (s_logic.GuestState() == Logic::G_NONE || id == s_logic.From()) s_hostSpot = h;
        bool both = s_logic.HostState() == Logic::H_WAIT;
        if (s_logic.OnAsk(id, now)) {
            if (both) Toast("Ihr kaempft beide: jeder fuer sich", "");
            else App::AsciiFold(name, s_fromName, sizeof(s_fromName));
            Log::Write("koop: Anfrage von J%u%s", (unsigned)id, both ? " (gleichzeitig)" : "");
        }
    } else if (p.type == MMO_PKT_EVENT_RESP) {
        if (p.btype == ACK_BTYPE) {
            u8 f = (u8)(p.msg[MAGIC_LEN] - 'A');
            if (s_logic.HostState() == Logic::H_WAIT && id == s_logic.Partner() && f < 8) {
                if (!s_ackAt || f != s_ack)
                {
                    Proto::CopyText(s_otherBuild, sizeof(s_otherBuild), p.msg + MAGIC_LEN + 1);
                    Log::Write("koop: J%u hat die Frage (Haken %d, frei %d, Teleport %d, Bau '%s')", (unsigned)id, f & ACK_HOOK ? 1 : 0,
                               f & ACK_CANJOIN ? 1 : 0, f & ACK_WARP ? 1 : 0, s_otherBuild);
                }
                s_ack = f; s_ackAt = now;
            }
        } else if (p.btype == 1) {
            if (s_logic.OnYes(id, now)) Log::Write("koop: J%u sagt ja", (unsigned)id);
        } else if (p.btype == STEP_BTYPE) {
            s_step = p.msg[MAGIC_LEN];
            Log::Write("koop: J%u meldet: %s", (unsigned)id, StepText(s_step));
        } else if (p.btype == HERE_BTYPE) {
            if (s_logic.OnHere(id)) { Toast("%s ist da!", name); Log::Write("koop: J%u ist da", (unsigned)id); }
        } else if (s_logic.OnNo(id)) Log::Write("koop: J%u sagt noch nicht", (unsigned)id);
    } else {
        bool trip = s_trip == T_READY && !s_tripHome && id == s_tripHost;      // noch nicht losgegangen: hier bleiben
        if (trip) EndTrip();
        if (s_logic.OnEnd(id) || trip) Toast("%s kaempft allein weiter", name);
    }
    return true;
}

void OnLeave(u8 id) { Lock l(s_mutex); s_logic.OnLeave(id); }
void OnSessionLost() { Lock l(s_mutex); s_logic.OnLost(); }
void Tick(u64 now, bool canJoin) { s_canJoin = canJoin; Lock l(s_mutex); s_logic.Tick(now); }

static int Width(const char *s) { return (int)OSD::GetTextWidth(true, s); }

static void Panel(const Screen &s, const char *a, const char *b, const Color &edge) {
    int wa = Width(a), wb = b[0] ? Width(b) : 0, w = (wa > wb ? wa : wb) + 20, h = b[0] ? 44 : 26;
    if (w > 392) w = 392;
    int x = (400 - w) / 2, y = 30;
    s.DrawRect((u32)x, (u32)y, (u32)w, (u32)h, Color(8, 32, 52), true);
    s.DrawRect((u32)x, (u32)y, (u32)w, (u32)h, edge, false);
    s.DrawSysfont(a, (u32)(wa < w ? (400 - wa) / 2 : x + 4), (u32)(y + 5), Color::White);
    if (b[0]) s.DrawSysfont(b, (u32)(wb < w ? (400 - wb) / 2 : x + 4), (u32)(y + 23), Color(244, 213, 141));
}

bool Draw(const Screen &top, u64 now) {
    static u32 prev = 0;
    static u64 bSince = 0;
    static u64 lSince = 0;
    u32 down = Controller::GetKeysDown(), pressed = down & ~prev;
    prev = down;

    char a[64] = "", b[64] = "";
    Color edge(244, 213, 141);
    Out o = { SEND_NONE, 0 };
    u8 hereTo = 0, stepTo = 0;
    char step = 0;
    {
        Lock l(s_mutex);
        if (s_logic.HostState() == Logic::H_WAIT || s_logic.HostState() == Logic::H_COMING) {
            if (!(down & Key::B)) bSince = 0;
            else if (!bSince) bSince = now;
            else if (now - bSince >= 1000) {
                bSince = 0;
                if (s_logic.GiveUp(o)) Log::Write("koop: Host kaempft allein");
            }
            u64 ref = s_ackAt ? s_ackAt : s_waitFrom;
            const char *f = "Warte auf %s ...";
            if (s_logic.HostState() == Logic::H_COMING) f = s_step == STEP_READY ? "%s muss kurz stillstehen" : s_step == STEP_STILL || s_step == STEP_LOST ? "%s: Teleport hat nicht geklappt" : "%s kommt zu dir ...";
            else if (now > ref && now - ref > 5000) f = "%s antwortet nicht (Bau-Nummer gleich?)";
            else if (s_ackAt && !(s_ack & ACK_CANJOIN)) f = "%s kann gerade nicht (Kampf/Laden)";
            else if (s_logic.SaidNo()) f = "%s kommt noch nicht";
            else if (s_ackAt && strcmp(s_otherBuild, BUILD) != 0) f = "%s hat einen anderen Bau!";
            snprintf(a, sizeof(a), f, s_partnerName);
            snprintf(b, sizeof(b), "B halten: allein kaempfen");
        } else {
            bSince = 0;
            static Logic::Guest shown = Logic::G_NONE;
            Logic::Guest g = s_canJoin ? s_logic.GuestState() : Logic::G_NONE;
            if (g != shown) { shown = g; if (g == Logic::G_ASKED) Log::Write("koop: Frage wird angezeigt"); }
            if (g != Logic::G_NONE) {
                bool later = s_logic.GuestState() == Logic::G_LATER;
                Game::LocalState st = Game::Snapshot();
                bool warp = s_warpOk && s_hostSpot.ok;
                bool mounted = warp && !OnFoot(st);
                if (mounted) snprintf(b, sizeof(b), "Steig erst ab, dann START");
                if ((pressed & Key::Start) && !mounted) {
                    if (s_logic.Answer(true, o)) {
                        if (warp) {
                            s_target = s_hostSpot; s_tripHost = o.to; s_tripHome = false;
                            s_trip = T_READY; s_tripAt = now;
                            step = STEP_READY; stepTo = o.to;
                        } else {                                  // Host auf dem Wasser oder andere Spielversion
                            s_logic.Arrived(now);
                            hereTo = stepTo = o.to;
                            step = s_warpOk ? STEP_NOSPOT : STEP_NOWARP;
                            Toast("Dabei, aber hier geht kein Teleport", "");
                        }
                    }
                } else if (pressed & Key::L) s_logic.Answer(false, o);
                if (later) snprintf(a, sizeof(a), "%s wartet auf dich (START)", s_fromName);
                else {
                    snprintf(a, sizeof(a), "%s: Trainerkampf! Dazukommen?", s_fromName);
                    if (!mounted) snprintf(b, sizeof(b), "START: Ja     L: Noch nicht");
                    edge = Color(255, 122, 89);
                }
                lSince = 0;
            } else if (s_trip == T_READY) {
                snprintf(a, sizeof(a), "Teleport: bleib kurz stehen");
            } else if (s_trip == T_NONE && s_home.ok && s_canJoin && (down & Key::L)) {   // zurueck
                if (!lSince) lSince = now;
                else if (now - lSince >= 1500) {
                    lSince = 0;
                    s_target = s_home; s_tripHome = true; s_trip = T_READY; s_tripAt = now;
                } else snprintf(a, sizeof(a), "L halten: zurueck zu deinem Ort");
            } else lSince = 0;
        }
        if (!a[0] && s_toast[0]) {
            if (now - s_toastAt < (s_toast2[0] ? 5000 : 3500)) { snprintf(a, sizeof(a), "%s", s_toast); snprintf(b, sizeof(b), "%s", s_toast2); }
            else s_toast[0] = 0;
        }
    }
    Post(o);
    if (step) { Tell(stepTo, step); Log::Write("koop: START gedrueckt: %s", StepText(step)); }
    if (hereTo) UiSendSimple(MMO_PKT_EVENT_RESP, hereTo, HERE_BTYPE, MAGIC);
    if (!a[0]) return false;
    Panel(top, a, b, edge);
    return true;
}

} // namespace Coop
