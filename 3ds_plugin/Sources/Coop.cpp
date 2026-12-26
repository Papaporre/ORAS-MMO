#include "Coop.hpp"
#include "CoopLogic.hpp"
#include "App.hpp"
#include "GameHook.hpp"
#include "Log.hpp"
#include "Players.hpp"
#include <cstdio>
#include <cstring>

using namespace CTRPluginFramework;

void UiSendSimple(u8 type, u8 anim, u8 btype, const char *msg);   // main.cpp

namespace Coop {

static const u32  FN_BATTLE_UPDATE = 0x003DAF30;   // EventBattleCall::Update(this, GameSystem*)
static const u8   COOP_BTYPE = 3;                  // EVENT_*: 1 Kampf / 2 Tausch / 3 Koop-Trainerkampf
static const char MAGIC[] = "KOOP1";

static Mutex s_mutex;
static Logic s_logic;
static Hook  s_hook;
static bool  s_on = false;
static volatile bool s_canJoin = false;
static char  s_partnerName[16] = "", s_fromName[16] = "";
static char  s_toast[48] = "";
static u64   s_toastAt = 0;

static void Toast(const char *fmt, const char *name) {
    char t[64];
    snprintf(t, sizeof(t), fmt, name);
    App::AsciiFold(t, s_toast, sizeof(s_toast));
    s_toastAt = osGetTime();
}

static void Post(const Out &o) {
    if (o.what == SEND_ASK)      UiSendSimple(MMO_PKT_EVENT_REQ, o.to, COOP_BTYPE, MAGIC);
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

static bool TrainerBattleNotStarted(u32 ev) {
    if ((ev & 3) || !Process::CheckAddress(ev, MEMPERM_READ) || !Process::CheckAddress(ev + 0x20, MEMPERM_READ)) return false;
    if (*(volatile u32 *)(ev + 0x18) != 0) return false;                       // Zustand: schon begonnen
    u32 setup = *(volatile u32 *)(ev + 0x20);
    return setup && Process::CheckAddress(setup, MEMPERM_READ) && *(volatile u8 *)setup == 1;   // 0 wild, 1 Trainer
}

static u32 BattleUpdateHook(u32 ev, u32 gs) {
    if (TrainerBattleNotStarted(ev)) {
        char name[16] = "";
        u8 keep;
        { Lock l(s_mutex); keep = s_logic.HostState() == Logic::H_WAIT ? s_logic.Partner() : 0; }
        u8 partner = FindPartner(keep, name, sizeof(name));
        Out o;
        bool hold, begin;
        {
            Lock l(s_mutex);
            begin = s_logic.HostState() == Logic::H_IDLE;
            hold = s_logic.Hold(partner, osGetTime(), o);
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
    Log::Write("koop: Plugin mit Koop-Kaempfen, Schritt 1");
    if (!GameHook::Active()) { Log::Write("koop: aus, Spielversion passt nicht"); return false; }   // nichts anfassen
    static const u32 kHead[4] = { 0xE92D41F0, 0xE1A04000, 0xE1A05001, 0xE5900018 };   // push / mov / mov / ldr [r0,#0x18]
    for (int i = 0; i < 4; i++) {
        u32 v = 0;
        if (!Process::Read32(FN_BATTLE_UPDATE + i * 4, v) || v != kHead[i]) { Log::Write("koop: Code passt nicht, aus"); return false; }
    }
    s_hook.InitializeForMitm(FN_BATTLE_UPDATE, (u32)BattleUpdateHook);
    HookResult r = s_hook.Enable();
    s_on = r == HookResult::Success;
    Log::Write("koop: Haken an EventBattleCall %s (%d)", s_on ? "ok" : "fehlgeschlagen", (int)r);
    return s_on;
}

bool OnPacket(const PlayerPacket &p, const char *name, u64 now) {
    if (p.type != MMO_PKT_EVENT_REQ && p.type != MMO_PKT_EVENT_RESP && p.type != MMO_PKT_EVENT_END) return false;
    if (memcmp(p.msg, MAGIC, sizeof(MAGIC)) != 0) return false;
    if (p.anim != App::MyId()) return true;                // Koop-Paket, aber nicht fuer mich
    u8 id = p.player_id;
    Lock l(s_mutex);
    if (p.type == MMO_PKT_EVENT_REQ) {
        bool both = s_logic.HostState() == Logic::H_WAIT;
        if (s_logic.OnAsk(id, now)) {
            if (both) Toast("Ihr kaempft beide: jeder fuer sich", "");
            else App::AsciiFold(name, s_fromName, sizeof(s_fromName));
            Log::Write("koop: Anfrage von J%u%s", (unsigned)id, both ? " (gleichzeitig)" : "");
        }
    } else if (p.type == MMO_PKT_EVENT_RESP) {
        if (p.btype == 1) {
            if (s_logic.OnYes(id)) { Toast("%s ist dabei!", name); Log::Write("koop: J%u sagt ja", (unsigned)id); }
        } else if (s_logic.OnNo(id)) Log::Write("koop: J%u sagt noch nicht", (unsigned)id);
    } else if (s_logic.OnEnd(id)) {
        Toast("%s kaempft allein weiter", name);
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
    if (!s_on) return false;
    static u32 prev = 0;
    static u64 bSince = 0;
    u32 down = Controller::GetKeysDown(), pressed = down & ~prev;
    prev = down;

    char a[64] = "", b[64] = "";
    Color edge(244, 213, 141);
    Out o = { SEND_NONE, 0 };
    {
        Lock l(s_mutex);
        if (s_logic.HostState() == Logic::H_WAIT) {
            if (!(down & Key::B)) bSince = 0;
            else if (!bSince) bSince = now;
            else if (now - bSince >= 1000) {
                bSince = 0;
                if (s_logic.GiveUp(o)) Log::Write("koop: Host kaempft allein");
            }
            snprintf(a, sizeof(a), s_logic.SaidNo() ? "%s kommt noch nicht" : "Warte auf %s ...", s_partnerName);
            snprintf(b, sizeof(b), "B halten: allein kaempfen");
        } else {
            bSince = 0;
            if (s_logic.GuestState() != Logic::G_NONE && s_canJoin) {
                bool later = s_logic.GuestState() == Logic::G_LATER;
                if (pressed & Key::Start) {
                    if (s_logic.Answer(true, o)) Toast("Du bist dabei!", "");
                } else if (pressed & Key::L) s_logic.Answer(false, o);
                if (later) snprintf(a, sizeof(a), "%s wartet auf dich (START)", s_fromName);
                else {
                    snprintf(a, sizeof(a), "%s: Trainerkampf! Dazukommen?", s_fromName);
                    snprintf(b, sizeof(b), "START: Ja     L: Noch nicht");
                    edge = Color(255, 122, 89);
                }
            }
        }
        if (!a[0] && s_toast[0]) {
            if (now - s_toastAt < 3500) snprintf(a, sizeof(a), "%s", s_toast);
            else s_toast[0] = 0;
        }
    }
    Post(o);
    if (!a[0]) return false;
    Panel(top, a, b, edge);
    return true;
}

} // namespace Coop
