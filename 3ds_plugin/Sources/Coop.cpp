#include "Coop.hpp"
#include "CoopLogic.hpp"
#include "CoopWire.hpp"
#include "CoopFight.hpp"
#include "CoopMirror.hpp"
#include "CoopKeys.hpp"
#include "CoopStoryGame.hpp"
#include "GameText.hpp"
#include "App.hpp"
#include "Config.hpp"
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
void UiSendRaw(u8 type, u8 anim, u8 btype, const void *spot16, const char msg20[20]);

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
static const u8   BLOB_BTYPE = 7;                  // EVENT_RESP: Teil einer groesseren Nachricht (CoopWire.hpp)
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
static bool  s_tripStay = false;                    // nur die Karte neu laden: Figuren, die es nach der Szene nicht mehr gibt, verschwinden
static u64   s_tripAt = 0;
// Als Gast beim Host: Trainer in der Naehe entdecken einen nicht (sonst zieht der eigene, noch unbesiegte Trainer den
// Gast sofort in einen Kampf). Endet mit dem Rueckweg, beim Verlassen der Karte oder HIDE_DIST vom Ankunftsort entfernt.
static const u32   FN_IS_TRAINER = 0x004DC19C;     // bool(MM*): nur vom Blickfeld-Test benutzt (DllField 0x210D8)
static const float HIDE_DIST = 10 * 18.f;
static Hook  s_eyeHook;
static volatile bool s_hide = false;
static bool  s_eyeOn = false;
static u8    s_tripHost = 0;

// ---- Doppelkampf
static void Toast(const char *fmt, const char *name, const char *second = "");
static u8 FindPartner(u8 keep, char *name, size_t cap);
static Spot Here();
static Sender   s_out;                             // wartet auf den Netz-Thread
static Receiver s_in;
static u8       s_blobTo = 0, s_inFrom = 0;
static Team     s_team;                            // Host: Team des Mitspielers
static bool     s_haveTeam = false, s_joined = false;
static u64      s_teamWait = 0;
static Team     s_ownTeam;                         // Gast: das geschickte Team, auch fuer das Kampfbild
static volatile bool s_giveTeam = false;           // Gast: Team beim naechsten Bild einlesen und schicken
static bool     s_fightOk = false;
static Picker   s_pick;                            // Gast: Auswahlfenster
static bool     s_guestFight = false;              // Gast: Kampf laeuft beim Host
static u64      s_pickUntil = 0, s_guestSince = 0;
static Outcome  s_result;                          // Gast: Endstand, wartet auf den naechsten freien Moment
static bool     s_haveResult = false;
static CoopFight::Gain s_gains[TEAM_MAX];
static int      s_nGains = 0;
static bool     s_healed = false;
static u64      s_gainsAt = 0;
static CoopFight::Extra s_extra;                   // Gast: noch zu lernende Attacken, moegliche Entwicklungen
static int      s_learnAt = 0;
static CoopFight::LearnView s_learnView;
static Forget   s_forget;                          // Auswahlfenster "welche Attacke vergessen?"
static int      s_forgot = -1;                     // Entscheidung, wartet auf den Spiel-Thread
static u32      s_fightEv = 0;
static u32      s_doneEv = 0;                      // dieser Kampf ist schon vorbereitet

// ---- Besiegte Trainer teilen (CoopShare.hpp). Eigene Warteschlange: die des Kampfes wird bei jedem Kampf geleert
static TrainerShare s_share;
static Sender   s_shareOut;
static Receiver s_shareIn;
static u8       s_shareTo = 0, s_shareFrom = 0;
static bool     s_shareNew = false, s_shareGot = false, s_shareOk = true;
static u64      s_shareAt[MAX_MMO_PLAYERS] = {};    // wann zuletzt an diesen Spieler geschickt; 0 = noch nie oder veraltet
static int      s_shareCount = -1;
static const u32 EVENTWORK_OFF = 0x13140, EV_FLAGS = 0x2F4, TRAINER_FLAG = 0x6CC;   // im Spielstand: Schalter der Ereignisse
static const u32 MMM_LIST = 0x369C, MMM_COUNT = 0x36A0, MM_SIZE = 0xAB0;            // Figuren der Karte

// ---- Arenasieg und Kaempfe der Handlung teilen (CoopStory.hpp)
static Shot       s_shotBase, s_shotNow;           // nur Spiel-Thread: Stand vor dem Kampf / eben gelesen
static Shot       s_shotFree;                      // Host: Stand, als er zuletzt frei stand
static u64        s_freeAt = 0;                    // wann gelesen, 0 = noch nie
static u16        s_storyZone = 0;                 // Host: hier wurde gekaempft
static StoryWatch s_storyWatch;                    // Host: Kampf vorbei, Szene auch?
static char       s_storyWith[16] = "";            // Host: wer mitgekaempft hat
static StoryWin   s_storyOut, s_storyIn, s_storyPut;       // Host: zu schicken / Mitspieler: bekommen / Zwischenspeicher zum Senden
static char       s_storyTo[16] = "";              // Host: an wen (Name: die Nummer aendert sich beim Neuverbinden)
static StoryWin   s_storyQ[3];                     // Host: weitere Siege, solange die Antwort auf den vorigen fehlt (Reihenfolge zaehlt)
static char       s_storyQTo[3][16];
static int        s_storyQn = 0;
static int        s_storyTries = 0;                // Host: noch so oft senden, 0 = fertig
static u64        s_storyNext = 0, s_storyDoneAt = 0;
static bool       s_storyOpen = false;             // Host: noch keine Antwort
static bool       s_storyDone = false;             // Host: der Mitspieler hat eingetragen
static bool       s_storyHave = false;             // Mitspieler: wartet auf einen freien Moment
static u8         s_storyFrom = 0;
static u32        s_storyLast = 0;                 // Mitspieler: zuletzt entschiedene Nummer ...
static StoryAck   s_storyAck = {};                 // ... und die Antwort darauf
static u8         s_ackTo = 0;                     // Mitspieler: Antwort schicken an
enum StoryAskState : u8 { SA_NONE, SA_OPEN, SA_YES, SA_NO };
static StoryAskState s_storyAsk = SA_NONE;
static u64        s_storyAskAt = 0;
static int        s_storyOthers = 0;
static int        s_badges = -1;

bool SendBlob(u8 kind, const void *data) {
    Lock l(s_mutex);
    if (!s_blobTo) return false;
    return s_out.Put(kind, data);
}
bool FighterHere() {
    char n[16];
    return s_blobTo && App::IsConnected() && MMO::g_players.GetName(s_blobTo, n, sizeof(n));
}
static void PumpBlobs() {                          // Netz-Thread, je Durchlauf wenige Pakete (die Warteschlange fasst 16)
    int most;
    { Lock l(s_mutex); most = s_out.Pending() > 120 ? 2 : 5; }     // Relay: 120 Pakete je Sekunde, Vorrat 240. Ein Kampf hat etwa 90
    for (int i = 0; i < most; i++) {
        u8 f[FRAG], to;
        {
            Lock l(s_mutex);
            if (!s_blobTo || !s_out.Next(f)) return;
            to = s_blobTo;
        }
        char m[20];
        memcpy(m, MAGIC, MAGIC_LEN);
        memcpy(m + MAGIC_LEN, f + 16, FRAG - 16);
        UiSendRaw(MMO_PKT_EVENT_RESP, to, BLOB_BTYPE, f, m);
    }
}
static const char *KindText(u8 k) { return k == WIN_GYM ? "Arenasieg" : k == WIN_PROBE ? "Probe" : "Story-Sieg"; }
// Mit Lock. Diesen Sieg ab jetzt schicken
static void StorySend(const StoryWin &w, const char *to, u64 now) {
    s_storyOut = w;
    snprintf(s_storyTo, sizeof(s_storyTo), "%s", to);
    s_storyTries = w.kind == WIN_PROBE ? 2 : 40;            // alle 15 s, also 10 Minuten
    s_storyNext = now; s_storyDone = false; s_storyOpen = true;
}
static void StoryPut(u64 now) {                    // Netz-Thread, wenn der Weg frei ist: Antwort oder Arenasieg
    u8 to = 0;
    char want[16], name[16];
    {
        Lock l(s_mutex);
        if (s_shareOut.Pending()) return;
        if (s_ackTo) {
            StoryAck a = s_storyAck;
            if (s_shareOut.Put(B_STORYACK, &a)) s_shareTo = s_ackTo;
            s_ackTo = 0;
            return;
        }
        // Der vorige ist beantwortet (oder niemand hat sich mehr gemeldet): der naechste ist dran
        if (s_storyQn && (!s_storyOpen || (!s_storyTries && now > s_storyNext + 150000))) {
            char to[16];
            memcpy(to, s_storyQTo[0], sizeof(to));
            s_storyPut = s_storyQ[0];
            s_storyQn--;
            for (int i = 0; i < s_storyQn; i++) { s_storyQ[i] = s_storyQ[i + 1]; memcpy(s_storyQTo[i], s_storyQTo[i + 1], 16); }
            StorySend(s_storyPut, to, now);
        }
        if (!s_storyTries || now < s_storyNext) return;
        memcpy(want, s_storyTo, sizeof(want));
    }
    for (u8 id = 1; id <= MAX_MMO_PLAYERS && !to; id++)
        if (id != App::MyId() && MMO::g_players.GetName(id, name, sizeof(name)) && !strncmp(name, want, sizeof(name))) to = id;
    if (!to) return;                                        // gerade nicht da: spaeter
    Lock l(s_mutex);
    if (!s_storyTries || s_shareOut.Pending()) return;
    s_storyPut = s_storyOut;
    if (!s_shareOut.Put(B_STORY, &s_storyPut)) return;
    s_shareTo = to;
    s_storyTries--;
    s_storyNext = now + 15000;
    Log::Write("koop: %s an J%u geschickt", KindText(s_storyPut.kind), (unsigned)to);
}
static void OnStoryAck(u8 id, const StoryAck &a, u64 now) { // mit Lock
    if (a.id != s_storyOut.id || !s_storyOpen) return;
    s_storyOpen = false;
    Log::Write("koop: J%u zu %s #%08lX: %s (%u andere Werte verschieden)", (unsigned)id, KindText(s_storyOut.kind),
               (unsigned long)a.id, VerdictText(a.verdict), (unsigned)a.others);
    s_storyTries = 0;
    if (s_storyOut.kind == WIN_PROBE) return;
    bool gym = s_storyOut.kind == WIN_GYM;
    s_storyDone = a.verdict == V_DONE;
    s_storyDoneAt = now;
    if (a.verdict == V_DONE) Toast(gym ? "%s hat den Orden auch!" : "%s ist auch so weit!", s_storyTo);
    else if (a.verdict != V_ALREADY) Toast(gym ? "%s bekommt den Orden nicht" : "%s muss das selbst schaffen", s_storyTo, a.verdict == V_DECLINED ? "Er will selbst kaempfen" : "Verschiedene Spielstaende: selbst kaempfen");
}
static void PumpShare(u64 now) {                   // Netz-Thread: an jeden Mitspieler, bei Aenderung und alle 20 Sekunden
    for (int i = 0; i < 2; i++) {
        u8 f[FRAG], to = 0;
        if (!App::IsConnected()) return;
        {
            Lock l(s_mutex);
            if (!s_share.Known() || s_out.Pending()) return;
            if (s_shareNew) { s_shareNew = false; memset(s_shareAt, 0, sizeof(s_shareAt)); }
            to = s_shareTo;
        }
        char name[16];
        if (!to) { StoryPut(now); Lock l(s_mutex); to = s_shareTo; }
        if (!to) for (u8 id = 1; id <= MAX_MMO_PLAYERS && !to; id++)
            if (id != App::MyId() && (!s_shareAt[id - 1] || now - s_shareAt[id - 1] > 20000) && MMO::g_players.GetName(id, name, sizeof(name))) to = id;
        if (!to) return;
        {
            Lock l(s_mutex);
            if (!s_shareOut.Pending()) {
                Beaten b;
                s_share.Make(Cfg::KoopHost(), b);
                b.badges = s_badges > 0 ? (u8)s_badges : 0;
                int n = 0;
                for (int k = 0; k < TRAINERS; k++) n += b.bits[k >> 3] >> (k & 7) & 1;
                if (!s_shareAt[to - 1] || n != s_shareCount) Log::Write("koop: %d besiegte Trainer an J%u geschickt", n, (unsigned)to);
                s_shareCount = n;
                s_shareOut.Put(B_BEATEN, &b);
                s_shareTo = to;
                s_shareAt[to - 1] = now;
            }
            if (!s_shareOut.Next(f)) { s_shareTo = 0; return; }
            if (!s_shareOut.Pending()) s_shareTo = 0;
        }
        char m[20];
        memcpy(m, MAGIC, MAGIC_LEN);
        memcpy(m + MAGIC_LEN, f + 16, FRAG - 16);
        UiSendRaw(MMO_PKT_EVENT_RESP, to, BLOB_BTYPE, f, m);
    }
}
static void OnShare(u8 id, const u8 f[FRAG]) {     // mit Lock
    if (id != s_shareFrom) { s_shareIn.Clear(); s_shareFrom = id; }
    u8 kind = s_shareIn.Feed(f);
    u64 now = osGetTime();
    if (kind == B_STORYACK) { StoryAck a; memcpy(&a, s_shareIn.Data(), sizeof(a)); OnStoryAck(id, a, now); return; }
    if (kind == B_STORY) {
        u32 num;
        memcpy(&num, s_shareIn.Data(), 4);
        if (num == s_storyLast) { s_ackTo = id; return; }   // schon entschieden: nur noch einmal antworten
        if (s_storyHave && num == s_storyIn.id) { s_storyFrom = id; return; }
        if (s_storyHave && s_storyIn.kind != WIN_PROBE && ((const StoryWin *)s_shareIn.Data())->kind == WIN_PROBE) return;    // ein echter Sieg wartet noch
        memcpy(&s_storyIn, s_shareIn.Data(), sizeof(s_storyIn));
        s_storyHave = true; s_storyFrom = id; s_storyAsk = SA_NONE;
        return;
    }
    if (kind != B_BEATEN) return;
    Beaten b;
    memcpy(&b, s_shareIn.Data(), sizeof(b));
    // Er hatte den Orden schon und hat ihn jetzt nicht mehr: ohne Speichern neu geladen. Noch einmal anbieten
    if (s_storyDone && s_storyOut.kind == WIN_GYM && now - s_storyDoneAt > 45000 && !s_storyTries && b.badges == s_storyOut.before) {
        char name[16];
        if (MMO::g_players.GetName(id, name, sizeof(name)) && !strncmp(name, s_storyTo, sizeof(name))) {
            s_storyOut.id++; s_storyOut.again = 1; s_storyTries = 40; s_storyNext = 0; s_storyDone = false; s_storyOpen = true;
            Log::Write("koop: J%u hat den Orden nicht mehr, noch einmal", (unsigned)id);
        }
    }
    int n = s_share.Take(b);
    if (n) Log::Write("koop: %d besiegte Trainer von J%u%s", n, (unsigned)id, b.full ? " (Host)" : "");
    if (n && n <= 3 && s_shareGot) Toast("Trainer besiegt!", "", "Gilt jetzt fuer euch beide");
    s_shareGot = true;
}

static void StoryLog(const StoryWin &w) {
    Log::Write("koop:   Orden %02X -> %02X, %u Schalter, %u Werte, %u Items, Siegerteam %d", (unsigned)w.before, (unsigned)w.after,
               (unsigned)w.nFlags, (unsigned)w.nWorks, (unsigned)w.nItems, w.gym == 0xFF ? -1 : (int)w.gym);
    char t[200];
    int n = 0;
    t[0] = 0;
    for (int i = 0; i < w.nFlags && n < 170; i++) n += snprintf(t + n, sizeof(t) - n, " %s%X", w.flags[i] & 0x8000 ? "+" : "-", (unsigned)(w.flags[i] & 0x7FFF));
    if (n) Log::Write("koop:   Schalter%s", t);
    n = 0;
    for (int i = 0; i < w.nWorks && n < 170; i++) n += snprintf(t + n, sizeof(t) - n, " %X:%u>%u", (unsigned)w.work[i].id, (unsigned)w.work[i].before, (unsigned)w.work[i].after);
    if (n) Log::Write("koop:   Werte%s", t);
    n = 0;
    for (int i = 0; i < w.nItems && n < 170; i++) n += snprintf(t + n, sizeof(t) - n, " %u%s%u", (unsigned)w.item[i].id, w.item[i].count & ITEM_TAKE ? "-" : "x", (unsigned)(w.item[i].count & ITEM_NUM));
    if (n) Log::Write("koop:   Items%s", t);
    if (w.mega || w.menu) Log::Write("koop:   Mega %u, Menue %lX", (unsigned)w.mega, (unsigned long)w.menu);
}
// Host: Kampf mit dem Mitspieler beginnt. Verglichen wird mit dem Stand, als der Host zuletzt frei stand: die Szene hat
// vielleicht schon etwas geaendert. Laeuft sie noch vom vorigen Kampf her, bleibt es bei dessen Anfang.
static void StoryBegin(u32 gs, const char *with) {
    u32 gm = *(volatile u32 *)(gs + 0x1C);
    if (!s_storyWatch.On()) {
        if (s_freeAt) s_shotBase = s_shotFree;
        else if (!CoopStory::Read(gm, s_shotBase)) return;
    }
    s_storyZone = *(volatile u16 *)(gm + 0x124);
    snprintf(s_storyWith, sizeof(s_storyWith), "%s", with);
    s_storyWatch.Begin();
}
// Host, auf der Karte: ist die Szene vorbei, den Unterschied schicken
static void StoryHost(u32 gm, bool free, u64 now) {
    int b = s_badges;
    if (b < 0) { s_freeAt = 0; s_storyWatch.Stop(); return; }           // Titelbild oder anderer Spielstand
    if (!s_storyWatch.On()) {
        if (free && !s_fightEv && (!s_freeAt || now - s_freeAt >= 250)) s_freeAt = CoopStory::Read(gm, s_shotFree) ? now : 0;
        return;
    }
    if (!s_storyWatch.Over(free && !s_fightEv, now)) return;
    s_freeAt = 0;
    if (!CoopStory::Read(gm, s_shotNow)) return;
    static StoryWin w;
    bool gym = b & ~s_shotBase.badges;
    DiffResult r = MakeWin(s_shotBase, s_shotNow, gym ? WIN_GYM : WIN_STORY, (u32)now | 1, w);
    if (!gym && (!CoopStory::StoryReady() || (r == DIFF_OK && !IsStory(w)))) w.kind = WIN_PROBE;
    w.zone = s_storyZone;
    w.zoneEnd = *(volatile u16 *)(gm + 0x124);
    Log::Write("koop: %s in Zone %u (jetzt %u): %s", w.kind == WIN_PROBE ? "normaler Trainer, Probe" : w.kind == WIN_GYM ? "ARENASIEG" : "STORY-SIEG",
               (unsigned)w.zone, (unsigned)w.zoneEnd, r == DIFF_OK ? "ok" : r == DIFF_BADGE ? "Orden passen nicht, wird nicht geteilt" :
               r == DIFF_GIFT ? "Pokemon bekommen, wird nicht geteilt" : "zu viel geaendert, wird nicht geteilt");
    StoryLog(w);
    if (r != DIFF_OK) {
        if (r == DIFF_GIFT) Toast("%s muss das selbst machen", s_storyWith, "Sonst fehlt ihm das Pokemon");
        else if (w.kind != WIN_PROBE) Toast("Fortschritt wird nicht geteilt", "", "Dein Mitspieler muss selbst kaempfen");
        return;
    }
    Lock l(s_mutex);
    bool probe = w.kind == WIN_PROBE;
    if (probe && s_storyOut.kind != WIN_PROBE && (s_storyOpen || (s_storyDone && s_storyOut.kind == WIN_GYM))) return;      // ein echter Sieg geht vor: unterwegs oder vielleicht noch einmal noetig
    if (s_storyQn || (s_storyOpen && s_storyOut.kind != WIN_PROBE)) {
        if (probe) return;
        if (s_storyQn >= 3) { Toast("Fortschritt wird nicht geteilt", "", "Dein Mitspieler antwortet nicht"); return; }
        s_storyQ[s_storyQn] = w;
        memcpy(s_storyQTo[s_storyQn++], s_storyWith, 16);
        Log::Write("koop: wartet, bis der vorige Sieg beantwortet ist (%d)", s_storyQn);
        return;
    }
    StorySend(w, s_storyWith, now);
}
static void SaveBefore(const Shot &me, bool gym) {                    // fuer den Notfall: der Stand vor dem Eintragen
    char path[40];
    snprintf(path, sizeof(path), gym ? "koop_vor_orden_%d.bin" : "koop_vor_story_%d.bin", Ones(me.badges) + (gym ? 1 : 0));
    File f;
    bool ok = File::Open(f, path, File::RWC | File::TRUNCATE) == 0 && f.Write(&me, sizeof(me)) == 0;
    Log::Write("koop: Sicherung %s %s", path, ok ? "geschrieben" : "FEHLER");
}
// Mitspieler, wenn er frei steht und nichts anderes offen ist
static void StoryGuest(u32 gs, u32 gm, bool free, u64 now) {
    static u64 since = 0;
    static StoryWin w;
    StoryAskState asked;
    {
        Lock l(s_mutex);
        bool ready = s_storyHave && free && !s_guestFight && !s_haveResult && !s_extra.misses && !s_extra.grown && s_trip == T_NONE && !s_storyWatch.On() && !s_fightEv;
        if (!ready) { since = 0; return; }
        if (!since) since = now;
        if (now - since < 1000) return;
        asked = s_storyAsk;
        if (asked == SA_OPEN) {
            if (now - s_storyAskAt < 120000) return;
            asked = SA_NO;                                  // keine Antwort: nichts tun
        }
        w = s_storyIn;
    }
    since = 0;
    Verdict v = V_BAD;
    int others = 0;
    u16 which[SM_OTHERS];
    if (CoopStory::Read(gm, s_shotNow)) v = JudgeWin(w, s_shotNow, others, which);
    else if (CoopStory::Ready()) return;                    // gerade nicht lesbar
    // Nach dem letzten Orden kommen Siegesstrasse und Liga: dort gilt ein Sieg nur, wenn man auch wirklich dabei ist
    u16 zone = *(volatile u16 *)(gm + 0x124);
    if (w.kind == WIN_STORY && w.after == 0xFF && (v == V_OK || v == V_ASK) && zone != w.zone && zone != w.zoneEnd) v = V_PLACE;
    if (v == V_OK && w.again) v = V_ASK;                    // vielleicht hat er mit Absicht neu geladen
    if (asked == SA_NONE) {
        Log::Write("koop: %s #%08lX: %s", KindText(w.kind), (unsigned long)w.id, VerdictText(v));
        StoryLog(w);
        for (int i = 0; i < others && i < SM_OTHERS; i++)
            Log::Write("koop:   anders: %X Host %u, du %u", (unsigned)which[i], (unsigned)w.was[which[i] - SW_BASE], (unsigned)s_shotNow.works[which[i] - SW_BASE]);
        if (others > SM_OTHERS) Log::Write("koop:   ... insgesamt %d", others);
    }
    bool gym = w.kind == WIN_GYM;
    if (w.kind != WIN_PROBE) {
        if (v == V_ASK && asked == SA_NONE) {
            Lock l(s_mutex);
            if (s_storyIn.id == w.id) { s_storyAsk = SA_OPEN; s_storyAskAt = now; s_storyOthers = others; }
            return;
        }
        if (v == V_ASK && asked == SA_NO) v = V_DECLINED;
        if (v == V_OK || v == V_ASK) {
            SaveBefore(s_shotNow, gym);
            v = CoopStory::Apply(gs, w, s_shotNow);
            Log::Write("koop: %s %s, Orden jetzt %02X", KindText(w.kind), VerdictText(v), (unsigned)CoopStory::Badges(gm));
            s_freeAt = 0;                                   // der gemerkte Stand ist jetzt veraltet
        }
    }
    Lock l(s_mutex);
    if (s_storyIn.id == w.id) { s_storyHave = false; s_storyAsk = SA_NONE; }
    s_storyLast = w.id;
    s_storyAck = StoryAck{ w.id, (u8)v, (u8)(others > 255 ? 255 : others) };
    s_ackTo = s_storyFrom;
    if (w.kind == WIN_PROBE) return;
    if (v == V_DONE) {
        Toast(gym ? "Orden erhalten!" : "Story geschafft, gilt auch fuer dich!", "", "Kurz pruefen, dann speichern");
        bool seen = false;                                  // andere Schalter als die der Trainer lassen Figuren kommen und gehen
        for (int i = 0; i < w.nFlags; i++) if (!TrainerFlag(w.flags[i] & 0x7FFF)) seen = true;
        if (seen && zone == w.zone && s_warpOk && s_trip == T_NONE && Here().ok) { s_tripStay = true; s_tripHome = false; s_trip = T_READY; s_tripAt = now; }
    } else if (v == V_BAG) Toast("Kein Platz im Beutel", "", gym ? "Orden nicht uebernommen" : "Fortschritt nicht uebernommen");
    else if (v != V_ALREADY) Toast(gym ? "Orden nicht uebernommen" : "Fortschritt nicht uebernommen", "",
                                   v == V_DECLINED ? "Du kannst selbst kaempfen" : v == V_PLACE ? "Du warst nicht beim Host" : "Spielstaende verschieden: kaempf selbst");
}

// Spiel-Thread, solange der Spieler auf der Karte ist
void ShareFrame(u32 gs, u32 gm, u32 mmm, bool free, u64 now) {
    if (CoopStory::Ready()) {
        s_badges = CoopStory::Badges(gm);
        StoryHost(gm, free, now);
        StoryGuest(gs, gm, free, now);
    }
    if (!s_shareOk) return;
    u32 ew = *(volatile u32 *)gm + EVENTWORK_OFF;
    static u32 checked = 0;
    if (ew != checked) {
        static const u32 kVt = 0x005DF40C;                  // Klasse EventWork; Omega Rubin 8 Bytes weiter
        if (!Process::CheckAddress(ew & ~0xFFFu, MEMPERM_READ) || !Process::CheckAddress((ew + 0x500) & ~0xFFFu, MEMPERM_READ)) return;
        u32 vt = *(volatile u32 *)ew;
        if (vt != kVt && vt != kVt + 8) { s_shareOk = false; Log::Write("koop: Trainer teilen aus (%08lX)", (unsigned long)vt); return; }
        checked = ew;
        Log::Write("koop: Trainer teilen bereit (%s)", Cfg::KoopHost() ? "Host" : "Mitspieler");
    }
    volatile u8 *flags = (volatile u8 *)(ew + EV_FLAGS);
    static u64 next = 0;
    if (now >= next) {
        next = now + 500;
        u8 own[TRAINER_BYTES];
        for (int i = 0; i < TRAINERS; i++) {
            u32 f = TRAINER_FLAG + i;
            if (!(i & 7)) own[i >> 3] = 0;
            own[i >> 3] |= (flags[f >> 3] >> (f & 7) & 1) << (i & 7);
        }
        Lock l(s_mutex);
        if (s_share.Own(own)) s_shareNew = true;
    }
    if (!free || !s_share.Any()) return;
    u32 list = *(volatile u32 *)(mmm + MMM_LIST), n = *(volatile u16 *)(mmm + MMM_COUNT);
    if ((list & 3) || !n || n > 256 || !Process::CheckAddress(list & ~0xFFFu, MEMPERM_READ) ||
        !Process::CheckAddress((list + n * MM_SIZE - 4) & ~0xFFFu, MEMPERM_READ)) return;
    for (u32 i = 0; i < n; i++) {
        u32 mm = list + i * MM_SIZE;
        if (!(*(volatile u32 *)(mm + 4) & 1)) continue;
        int t = TrainerOf(*(volatile u16 *)(mm + 0x18));    // die Figurart (+0x14) sagt es nicht: es gibt viele, die einen sehen
        if (!s_share.Shared(t)) continue;
        u32 f = TRAINER_FLAG + t;
        if (flags[f >> 3] >> (f & 7) & 1) continue;
        flags[f >> 3] |= 1 << (f & 7);
        Log::Write("koop: Trainer %d gilt jetzt als besiegt", t);
    }
}

static void OnBlob(u8 id, u8 kind, const u8 *d, u64 now) {   // mit Lock
    if (kind == B_TEAM) {
        memcpy(&s_team, d, sizeof(s_team));
        s_haveTeam = s_team.count >= 1 && s_team.count <= TEAM_MAX && id == s_logic.Partner();
        Log::Write("koop: Team von J%u: %u Pokemon", (unsigned)id, (unsigned)s_team.count);
    } else if (kind == B_ASK) {
        Ask a;
        memcpy(&a, d, sizeof(a));
        s_blobTo = id;
        s_guestFight = true; s_guestSince = now;
        s_pick.Start(a);
        s_pickUntil = now + a.seconds * 1000u;
        Log::Write("koop: du bist dran (#%u, Pokemon %u)", (unsigned)a.id, (unsigned)a.species);
    } else if (kind == B_RESULT) {
        memcpy(&s_result, d, sizeof(s_result));
        s_haveResult = s_result.count >= 1 && s_result.count <= TEAM_MAX;
        Log::Write("koop: Endstand von J%u: %u Pokemon", (unsigned)id, (unsigned)s_result.count);
    } else if (kind >= B_FIGHT) {
        if (id == s_blobTo) { if (kind == B_FIGHT) { s_guestFight = true; s_guestSince = now; } CoopMirror::OnBlob(kind, d); }
    } else if (kind == B_OVER) {
        s_pick.Stop();
        if (((const Over *)d)->id == 0) CoopMirror::HostDone();
        if (((const Over *)d)->id == 0) { if (s_guestFight && !CoopMirror::Active()) Toast("Der Kampf ist vorbei", "", "L lange halten: zurueck"); s_guestFight = false; }
    }
}

static Spot Here() {
    Game::LocalState st = Game::Snapshot();
    Spot s = { st.valid, st.zone, st.x, st.y, st.z, (u8)(st.facing8 & 7) };
    return s;
}
static bool OnFoot(const Game::LocalState &st) { return st.ride == 0 && st.moveState <= MOVE_RUN; }

static void Toast(const char *fmt, const char *name, const char *second) {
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
        char m[20];
        snprintf(m, sizeof(m), "%s%c%s", MAGIC, s.ok && OnFoot(st) && !TownMap::IsWaterZone(s.zone) ? '+' : '-', BUILD);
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
static void EndTrip() { s_trip = T_NONE; s_tripStay = false; }
static void Arrive(u64 now, u8 &tell) {
    if (s_tripStay) {}
    else if (!s_tripHome) { s_logic.Arrived(now); tell = s_tripHost; Toast(s_eyeOn ? "Du bist da! Trainer sehen dich hier nicht" : "Du bist da!", "", "L lange halten: zurueck"); }
    else { s_home.ok = false; s_hide = false; Toast("Wieder zurueck", ""); }
    Log::Write("koop: Teleport angekommen (%lu ms)", (unsigned long)(now - s_tripAt));
    EndTrip();
}

// Laeuft das Kampfbild, erscheint die Auswahl erst, wenn es bei der Runde angekommen ist (spaetestens 25 s vor Schluss)
// Mit dem echten Kampfmenue erscheint sie gar nicht.
static bool PickShown(u64 now) { return s_pick.State() != Picker::P_OFF && !CoopMirror::HasMenu() && (!CoopMirror::Behind() || s_pickUntil < now + 25000); }

// Solange das Kampffenster offen ist, gehoeren alle Tasten ihm. Danach bleibt die Sperre, bis alles losgelassen ist: sonst
// gilt das A, mit dem der Gast bestaetigt, im Spiel als neuer Druck und spricht die naechste Figur an.
static void KeyLock() {
    bool open;
    { Lock l(s_mutex); open = PickShown(osGetTime()) || s_forget.State() != Forget::F_OFF || CoopMirror::KeysOurs(); }
    bool want = open || (CoopKeys::Locked() && (Controller::GetKeysDown() != 0 || Touch::IsDown()));
    if (want != CoopKeys::Locked()) {
        CoopKeys::Set(want);
        Log::Write("koop: Tasten %s", want ? "nur fuer das Kampffenster" : "wieder frei");
    }
}

void FightFrame(u32 gs) {
    KeyLock();
    CoopFight::HookBattleModule();
    CoopMirror::HostFrame();
    CoopMirror::GuestFrame();
    if (!s_giveTeam) return;
    s_giveTeam = false;
    Team &t = s_ownTeam;
    if (!CoopFight::ReadTeam(gs, t)) { Log::Write("koop: eigenes Team nicht lesbar"); t.count = 0; }
    t.female = App::LocalModelId() == MMO_MODEL_MAY;
    bool ok = SendBlob(B_TEAM, &t);
    Log::Write("koop: eigenes Team geschickt (%u Pokemon, %s)", (unsigned)t.count, ok ? "ok" : "FEHLER");
}

static void ApplyResult(u32 gs) {
    static Outcome r;
    {
        Lock l(s_mutex);
        if (!s_haveResult) return;
        s_haveResult = false;
        r = s_result;
    }
    static CoopFight::Gain g[TEAM_MAX];
    static CoopFight::Extra x;
    int n = CoopFight::Apply(gs, r, g, x);
    if (n < 0) { Lock l(s_mutex); s_haveResult = true; return; }            // Team gerade nicht lesbar: naechstes Bild
    Lock l(s_mutex);
    memcpy(s_gains, g, sizeof(s_gains));
    s_nGains = CoopMirror::SawAll() ? 0 : n;                // im Kampf schon alles gesehen: kein zweites Fenster
    s_healed = x.healed; s_gainsAt = osGetTime();
    s_extra = x; s_learnAt = 0; s_forgot = -1; s_forget.Stop();
}

// Nach den EP: eine Attacke nach der anderen, dann die Entwicklungen. true = jetzt entwickeln (vorher Modelle entfernen)
bool GrowFrame(u32 gs, u64 now) {
    if (!s_extra.misses && !s_extra.grown) ApplyResult(gs);  // sonst erst den letzten Kampf zu Ende bringen
    CoopFight::Missed m;
    int slot;
    {
        Lock l(s_mutex);
        if (s_forget.State() != Forget::F_OFF || (!s_extra.misses && !s_extra.grown) || now - s_gainsAt < 3500) return false;
        slot = s_forgot;
        s_forgot = -1;
        if (s_learnAt < s_extra.misses) m = s_extra.miss[s_learnAt];
        else m.move = 0;
    }
    if (m.move) {
        if (slot >= 0) {                                    // entschieden; 4 = nicht lernen
            CoopFight::Learn(gs, m, slot);
            Lock l(s_mutex);
            s_learnAt++;
            return false;
        }
        CoopFight::LearnView v;
        bool ask = CoopFight::AskForget(gs, m, v);
        Lock l(s_mutex);
        if (ask) { s_learnView = v; s_forget.Start(v.move); s_nGains = 0; Log::Write("koop: %u will Attacke %u lernen", (unsigned)v.species, (unsigned)m.move); }
        else s_learnAt++;
        return false;
    }
    if (CoopFight::CanEvolve(gs, s_extra.grownMon, s_extra.grown)) return true;
    Lock l(s_mutex);
    s_extra.misses = s_extra.grown = 0;
    return false;
}
bool SendAction(u32 act, bool must) {
    Lock l(s_mutex);
    if (s_pick.State() == Picker::P_OFF || s_pick.Must() != must || !s_blobTo) return false;     // der Host hat (noch) nicht gefragt
    Action a = { s_pick.View().id, must, {}, act };
    if (!s_out.Put(B_ACTION, &a)) return false;
    s_pick.Stop();
    return true;
}

bool WatchFrame(u64 now) { return CoopMirror::WantStart(now); }
void Watch(u32 gs) {
    if (!CoopMirror::Start(gs, s_ownTeam)) Toast("Kampfbild geht hier nicht", "", "Du waehlst trotzdem mit");
}

void Evolve(u32 gs) {
    CoopFight::Ref mons[TEAM_MAX];
    int n;
    {
        Lock l(s_mutex);
        n = s_extra.grown;
        memcpy(mons, s_extra.grownMon, sizeof(mons));
        s_extra.misses = s_extra.grown = 0;                 // nur einmal: bricht der Spieler ab, fragt das Spiel beim naechsten Level
        s_nGains = 0;
    }
    CoopFight::Evolve(gs, mons, n);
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
            else if (now - s_tripAt > 20000 && s_tripStay) { Log::Write("koop: Karte nicht neu geladen, stand nicht still"); EndTrip(); }
            else if (now - s_tripAt > 20000) { Toast("Teleport abgebrochen", ""); step = STEP_STILL; stepTo = s_tripHost; EndTrip(); }
        } else if (s_trip == T_GOING) {
            if (free && zone != 0xFFFF && now - s_tripAt > 1200) Arrive(now, tell);
            else if (now - s_tripAt > 20000) { Log::Write("koop: Teleport ohne Ankunft (Zone %u)", (unsigned)zone); step = STEP_LOST; stepTo = s_tripStay ? 0 : s_tripHost; EndTrip(); }
        }
    }
    if (tell) UiSendSimple(MMO_PKT_EVENT_RESP, tell, HERE_BTYPE, MAGIC);
    if (step) { Tell(stepTo, step); Log::Write("koop: %s", StepText(step)); }
    return warp;
}

void Warp(u32 gs) {
    Spot t;
    bool stay;
    {
        Lock l(s_mutex);
        stay = s_tripStay;
        if (stay) { Spot h = Here(); if (h.ok) s_target = h; }
        t = s_target;
        if (!s_tripHome && !stay) { s_home = Here(); s_hide = true; }
        s_trip = T_GOING;
        s_tripAt = osGetTime();
    }
    if (!s_tripHome && !stay) Tell(s_tripHost, STEP_GOING);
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
    if (CoopMirror::IsEvent(ev)) {                          // Gast: das ist der Kampf des Hosts
        if (CoopMirror::Finish(ev, gs)) return 0x21;        // gibt das Spiel an derselben Stelle auch zurueck
        u32 r = HookContext::GetCurrent().OriginalFunction<u32>(ev, gs);
        CoopMirror::After(ev, r == 1);
        return r;
    }
    if (ev != s_doneEv && TrainerBattleNotStarted(ev)) {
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
            if (begin) { s_haveTeam = false; s_joined = false; s_teamWait = 0; }
            if (hold && begin) { s_out.Clear(); s_in.Clear(); s_blobTo = partner; s_waitFrom = osGetTime(); s_ackAt = 0; s_ack = 0; s_step = 0; s_otherBuild[0] = 0; }
            if (hold) App::AsciiFold(name, s_partnerName, sizeof(s_partnerName));
        }
        if (hold && begin) Log::Write("koop: Trainerkampf haelt an, frage J%u", (unsigned)partner);
        Post(o);
        if (hold) return 0;
        bool with, wait;
        {
            Lock l(s_mutex);
            u64 now = osGetTime();
            if (s_joined && !s_haveTeam && !s_teamWait) s_teamWait = now;
            wait = s_joined && !s_haveTeam && now - s_teamWait < 4000;      // Team ist noch unterwegs
            with = s_joined && s_haveTeam;
            if (wait) s_logic.Resume();
        }
        if (wait) return 0;
        s_doneEv = ev;
        CoopFight::Built b = CoopFight::UNCHANGED;
        if (s_fightOk) {
            static Team t;
            { Lock l(s_mutex); t = s_team; }
            char ascii[16];
            App::AsciiFold(name, ascii, sizeof(ascii));
            b = CoopFight::Build(ev, gs, with ? &t : nullptr, ascii);
            if (b == CoopFight::UNCHANGED && with) b = CoopFight::Build(ev, gs, nullptr, ascii);
        }
        if (b == CoopFight::PARTNER) {
            s_fightEv = ev;
            CoopFight::Begin(ev);
            char ascii[16];
            App::AsciiFold(name, ascii, sizeof(ascii));
            CoopMirror::HostSend(ev, s_team, ascii);         // s_team aendert sich erst mit der naechsten Frage
            StoryBegin(gs, name);
        }
        Log::Write("koop: Trainerkampf beginnt: %s", b == CoopFight::PARTNER ? "Doppelkampf mit Mitspieler" :
                   b == CoopFight::DOUBLE ? "Doppelkampf allein" : "unveraendert");
    }
    u32 state = s_fightEv == ev || s_doneEv == ev ? *(volatile u32 *)(ev + 0x18) : 0;
    u32 r = HookContext::GetCurrent().OriginalFunction<u32>(ev, gs);
    if (ev == s_doneEv && state) s_doneEv = 0;             // laeuft: dieselbe Adresse darf spaeter ein neuer Kampf sein
    if (ev == s_fightEv && state == 4) {
        // Die Auswahl "nur diese Plaetze" hat das Spiel jetzt uebernommen. Fuer die Auswertung muss sie weg: sonst gilt
        // eine Niederlage mit gesunden Pokemon auf Platz 4-6 nicht als Niederlage.
        *(volatile u32 *)(ev + 0x27C) &= ~1u;
    } else if (ev == s_fightEv && state >= 5) {
        s_fightEv = 0;
        CoopMirror::HostEnd();
        CoopFight::End();
    }
    return r;
}

bool Install() {
    Log::Write("koop: Plugin mit Koop-Kaempfen, Schritt 10 (Arenasiege und Kaempfe der Handlung gelten fuer beide), Bau %s", BUILD);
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
    s_fightOk = s_on && CoopFight::Resolve();
    if (s_fightOk) { CoopMirror::Resolve(); CoopStory::Resolve(); }
    CoopKeys::Install();
    return s_on;
}

static void OtherBuild(const char *name, const char *theirs) {      // mit Lock
    char b[48];
    snprintf(b, sizeof(b), "Du %s, Mitspieler %s", BUILD, theirs[0] ? theirs : "aelter");
    Toast("Kein Koop: verschiedene Bau-Nummern!", name, b);
    Log::Write("koop: verschiedene Bauten: %s", b);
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
    if (p.type == MMO_PKT_EVENT_REQ && p.msg[MAGIC_LEN] && strncmp(p.msg + MAGIC_LEN + 1, BUILD, sizeof(p.msg) - MAGIC_LEN - 1) != 0) {
        char b[8];
        Proto::CopyText(b, sizeof(b), p.msg + MAGIC_LEN + 1);
        OtherBuild(name, b);
        return true;
    }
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
                if (strcmp(s_otherBuild, BUILD) != 0) {      // sonst verstehen sich die beiden nur halb (EP gehen verloren)
                    s_logic.Refuse();
                    OtherBuild(name, s_otherBuild);
                }
            }
        } else if (p.btype == BLOB_BTYPE) {
            u8 f[FRAG];
            memcpy(f, &p.map_id, 16);
            memcpy(f + 16, p.msg + MAGIC_LEN, FRAG - 16);
            if (f[0] == B_BEATEN || f[0] == B_STORY || f[0] == B_STORYACK) { OnShare(id, f); return true; }
            if (id != s_inFrom) { s_in.Clear(); s_inFrom = id; }
            u8 kind = s_in.Feed(f);
            if (kind == B_CHOICE) { Choice c; memcpy(&c, s_in.Data(), sizeof(c)); if (id == s_blobTo) CoopFight::OnChoice(c); }
            else if (kind == B_ACTION) { Action a; memcpy(&a, s_in.Data(), sizeof(a)); if (id == s_blobTo) CoopFight::OnAction(a); }
            else if (kind) OnBlob(id, kind, s_in.Data(), now);
        } else if (p.btype == 1) {
            if (s_logic.OnYes(id, now)) Log::Write("koop: J%u sagt ja", (unsigned)id);
        } else if (p.btype == STEP_BTYPE) {
            s_step = p.msg[MAGIC_LEN];
            Log::Write("koop: J%u meldet: %s", (unsigned)id, StepText(s_step));
        } else if (p.btype == HERE_BTYPE) {
            if (s_logic.OnHere(id)) { s_joined = true; Toast("%s ist da!", name); Log::Write("koop: J%u ist da", (unsigned)id); }
        } else if (s_logic.OnNo(id)) Log::Write("koop: J%u sagt noch nicht", (unsigned)id);
    } else {
        bool trip = s_trip == T_READY && !s_tripHome && !s_tripStay && id == s_tripHost;      // noch nicht losgegangen: hier bleiben
        if (trip) EndTrip();
        if (s_logic.OnEnd(id) || trip) Toast("%s kaempft allein weiter", name);
    }
    return true;
}

static void GuestDone() { s_pick.Stop(); s_guestFight = false; CoopMirror::Lost(); }          // mit Lock
void OnLeave(u8 id) { Lock l(s_mutex); if (id >= 1 && id <= MAX_MMO_PLAYERS) s_shareAt[id - 1] = 0; if (id == s_shareTo) { s_shareTo = 0; s_shareOut.Clear(); } s_logic.OnLeave(id); if (id == s_blobTo) { GuestDone(); s_out.Clear(); s_blobTo = 0; } }
void OnSessionLost() { Lock l(s_mutex); s_shareTo = 0; s_shareOut.Clear(); memset(s_shareAt, 0, sizeof(s_shareAt)); s_logic.OnLost(); GuestDone(); s_out.Clear(); s_blobTo = 0; }
void Tick(u64 now, bool canJoin) {
    s_canJoin = canJoin;
    {
        Lock l(s_mutex);
        s_logic.Tick(now);
        if (s_pick.State() != Picker::P_OFF && now > s_pickUntil + 3000) s_pick.Stop();      // Host meldet sich nicht mehr
        if (s_guestFight && now - s_guestSince > 180000 && !CoopMirror::Active()) s_guestFight = false;
    }
    PumpBlobs();
    PumpShare(now);
}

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

static void Label(const Screen &s, const char *t, int x, int y, const Color &c) { s.DrawSysfont(t, (u32)x, (u32)y, c); }
static void Bar(const Screen &s, int x, int y, int w, int pct) {
    s.DrawRect((u32)x, (u32)y, (u32)w, 5, Color(30, 44, 58), true);
    if (pct > 0) s.DrawRect((u32)x, (u32)y, (u32)(w * pct / 100 > 0 ? w * pct / 100 : 1), 5,
                            pct > 50 ? Color(88, 208, 112) : pct > 20 ? Color(240, 192, 64) : Color(240, 80, 72), true);
}
static const char *MonName(u16 species) { const char *n = species ? GameText::Species(species) : nullptr; return n ? n : "-"; }

// Fenster des Gastes: oben die drei anderen Pokemon, unten die Attacken. Steuerkreuz + A, B = zurueck.
// Mit Kampfbild steht es auf dem unteren Bildschirm (320 breit), damit der Kampf oben frei bleibt.
static void DrawPick(const Screen &s, const Picker &p, int left) {
    const Ask &a = p.View();
    const Color bg(8, 32, 52), line(244, 213, 141), dim(120, 136, 150), sel(255, 122, 89), box(20, 52, 78);
    const int W = s.IsTop ? 400 : 320, y0 = s.IsTop ? 60 : 32, third = (W - 24) / 3, half = (W - 24) / 2;
    char t[64];
    s.DrawRect(4, (u32)y0, (u32)(W - 8), 176, bg, true);
    s.DrawRect(4, (u32)y0, (u32)(W - 8), 176, line, false);
    snprintf(t, sizeof(t), "%s Lv.%u   KP %u/%u", MonName(a.species), (unsigned)a.level, (unsigned)a.hp, (unsigned)a.hpMax);
    Label(s, t, 12, y0 + 3, Color::White);
    snprintf(t, sizeof(t), "%d s", left);
    Label(s, t, W - 12 - Width(t), y0 + 3, left <= 10 ? sel : line);
    static const u8 order[3] = { POS_FOE1, POS_FOE2, POS_HOST };
    bool aim = p.State() == Picker::P_TARGET;
    for (int i = 0; i < 3; i++) {
        int pos = order[i], x = 10 + i * (third + 2);
        bool on = aim && p.Target() == pos, can = !aim || (p.Mask(p.Move()) >> pos & 1);
        s.DrawRect((u32)x, (u32)(y0 + 24), (u32)third, 34, on ? sel : box, true);
        s.DrawRect((u32)x, (u32)(y0 + 24), (u32)third, 34, pos == POS_HOST ? Color(88, 208, 112) : line, false);
        Label(s, MonName(a.mon[pos].species), x + 5, y0 + 26, can && a.mon[pos].hp ? Color::White : dim);
        Bar(s, x + 5, y0 + 48, third - 10, a.mon[pos].hp);
    }
    if (p.State() == Picker::P_SWAP) {
        Label(s, p.Must() ? "Wen schickst du als naechstes?" : "Wechseln zu:", 12, y0 + 64, Color::White);
        for (int i = 0; i < TEAM_MAX - 1; i++) {
            const AskMon &m = a.swap[i].mon;
            int x = 10 + i * (half + 4);
            s.DrawRect((u32)x, (u32)(y0 + 86), (u32)half, 56, m.species && p.Swap() == i ? sel : box, true);
            if (!m.species) continue;
            Label(s, MonName(m.species), x + 8, y0 + 90, Color::White);
            snprintf(t, sizeof(t), "Lv.%u   KP %u%%", (unsigned)m.level, (unsigned)m.hp);
            Label(s, t, x + 8, y0 + 108, line);
            Bar(s, x + 8, y0 + 130, half - 18, m.hp);
        }
        Label(s, p.Must() ? "Steuerkreuz + A" : "A: wechseln   B: zurueck", 12, y0 + 154, line);
        return;
    }
    for (int i = 0; i < MOVES; i++) {
        int x = 10 + (i & 1) * (half + 4), y = y0 + 64 + (i >> 1) * 42;
        const AskMove &m = a.move[i];
        bool on = p.Move() == i;
        s.DrawRect((u32)x, (u32)y, (u32)half, 38, on ? (aim ? Color(150, 80, 60) : sel) : box, true);
        if (!m.id) continue;
        const char *n = GameText::Move(m.id);
        if (n) snprintf(t, sizeof(t), "%s", n); else snprintf(t, sizeof(t), "Attacke %u", (unsigned)m.id);
        Label(s, t, x + 6, y + 2, p.Usable(i) ? Color::White : dim);
        snprintf(t, sizeof(t), "AP %u/%u", (unsigned)m.pp, (unsigned)m.ppMax);
        Label(s, t, x + 6, y + 19, p.Usable(i) ? line : dim);
    }
    Label(s, aim ? "Welches Ziel?   A: los   B: zurueck" : p.CanSwap() ? "Dein Zug!   A: Attacke   X: wechseln" : "Dein Zug!   Steuerkreuz + A", 12, y0 + 154, line);
}

static const char *MoveName(u16 id, char *buf, size_t cap) {
    const char *n = GameText::Move(id);
    if (n) snprintf(buf, cap, "%s", n); else snprintf(buf, cap, "Attacke %u", (unsigned)id);
    return buf;
}

// Alle vier Plaetze voll: welche Attacke vergessen?
static void DrawForget(const Screen &s, const Forget &f, const CoopFight::LearnView &v, u16 wants) {
    const Color bg(8, 32, 52), line(244, 213, 141), sel(255, 122, 89), box(20, 52, 78);
    char t[96], a[40], b[40];
    bool sure = f.State() == Forget::F_SURE;
    s.DrawRect(4, 60, 392, 176, bg, true);
    s.DrawRect(4, 60, 392, 176, line, false);
    snprintf(t, sizeof(t), "%s (Lv.%u) will %s lernen!", MonName(v.species), (unsigned)v.level, MoveName(wants, a, sizeof(a)));
    Label(s, t, 12, 65, Color::White);
    if (!sure) snprintf(t, sizeof(t), "%s", f.HmHint() ? "Eine VM kann es nicht vergessen." : "Welche Attacke soll es vergessen?");
    else if (f.Sel() == MOVES) snprintf(t, sizeof(t), "%s wirklich nicht lernen?", a);
    else snprintf(t, sizeof(t), "%s wirklich vergessen?", MoveName(v.move[f.Sel()], b, sizeof(b)));
    Label(s, t, 12, 84, sure || f.HmHint() ? sel : line);
    for (int i = 0; i < MOVES; i++) {
        int x = 10 + (i & 1) * 192, y = 106 + (i >> 1) * 34;
        s.DrawRect((u32)x, (u32)y, 188, 30, f.Sel() == i ? sel : box, true);
        Label(s, MoveName(v.move[i], b, sizeof(b)), x + 8, y + 7, Color::White);
    }
    s.DrawRect(10, 176, 380, 30, f.Sel() == MOVES ? sel : box, true);
    snprintf(t, sizeof(t), "%s nicht lernen", a);
    Label(s, t, 18, 183, Color::White);
    Label(s, sure ? "A: ja   B: nein" : "Steuerkreuz + A", 12, 214, line);
}

// Nach dem Kampf, 8 Sekunden: was das eigene Team bekommen hat
static void DrawGains(const Screen &s, const CoopFight::Gain *g, int n, bool healed) {
    char t[80];
    int h = 26 + n * 36 + (healed ? 18 : 0);
    s.DrawRect(30, 28, 340, (u32)h, Color(8, 32, 52), true);
    s.DrawRect(30, 28, 340, (u32)h, Color(244, 213, 141), false);
    Label(s, "Dein Team nach dem Kampf", 40, 31, Color(244, 213, 141));
    int y = 50;
    for (int i = 0; i < n; i++, y += 36) {
        if (g[i].to > g[i].from) snprintf(t, sizeof(t), "%s  +%lu EP   Level %u!", MonName(g[i].species), (unsigned long)g[i].exp, (unsigned)g[i].to);
        else snprintf(t, sizeof(t), "%s  +%lu EP   Lv.%u", MonName(g[i].species), (unsigned long)g[i].exp, (unsigned)g[i].to);
        Label(s, t, 40, y, g[i].to > g[i].from ? Color(88, 208, 112) : Color::White);
        u16 w = g[i].learned ? g[i].learned : g[i].missed;
        const char *name = w ? GameText::Move(w) : nullptr;
        if (g[i].learned) snprintf(t, sizeof(t), "Neue Attacke: %s", name ? name : "?");
        else if (g[i].missed) snprintf(t, sizeof(t), "Will lernen: %s", name ? name : "?");
        else t[0] = 0;
        if (t[0]) Label(s, t, 52, y + 17, Color(200, 214, 226));
        else Bar(s, 52, y + 22, 160, g[i].hp);
    }
    if (healed) Label(s, "Alle besiegt: dein Team wurde geheilt", 40, y, Color(255, 122, 89));
}

static Picker s_pickView;                                 // Auswahl fuer den unteren Bildschirm
static int    s_pickLeft = 0;
static bool   s_pickBelow = false;
bool DrawBottom(const Screen &bottom) {
    if (!s_pickBelow) return false;
    DrawPick(bottom, s_pickView, s_pickLeft);
    return true;
}

bool Draw(const Screen &top, u64 now) {
    static u32 prev = 0;
    static u64 bSince = 0;
    static u64 lSince = 0;
    u32 down = Controller::GetKeysDown(), pressed = down & ~prev;
    prev = down;

    Picker &view = s_pickView;
    bool pick, hurry = false;
    int left = 0;
    static const struct { u32 key; Picker::Pad pad; } kPad[] = { { Key::DPadUp, Picker::UP }, { Key::DPadDown, Picker::DOWN },
        { Key::DPadLeft, Picker::LEFT }, { Key::DPadRight, Picker::RIGHT }, { Key::A, Picker::OK }, { Key::B, Picker::BACK }, { Key::X, Picker::OTHER } };
    {
        Choice c;
        bool done = false;
        Lock l(s_mutex);
        pick = PickShown(now);
        static bool was = false;
        if (pick && was) {                                  // erst ab dem zweiten Bild: kein gehaltener Knopf zaehlt
            for (const auto &k : kPad) if ((pressed & k.key) && s_pick.Press(k.pad, c)) { done = true; break; }
        }
        was = pick;
        if (done) {
            if (s_blobTo) s_out.Put(B_CHOICE, &c);
            Log::Write("koop: Auswahl geschickt: %s %u, Ziel %u", c.move >= SWAP ? "Teamplatz" : "Attacke", (unsigned)(c.move & (SWAP - 1)) + 1, (unsigned)c.target);
        }
        pick = PickShown(now);
        if (s_pick.State() != Picker::P_OFF) left = s_pickUntil > now ? (int)((s_pickUntil - now) / 1000) : 0;
        hurry = !pick && s_pick.State() != Picker::P_OFF && CoopMirror::HasMenu() && left <= 20;
        if (pick) view = s_pick;
    }
    s_pickLeft = left;
    s_pickBelow = pick && CoopMirror::Playing();
    if (pick && !s_pickBelow) { DrawPick(top, view, left); return true; }
    {
        static Forget f;
        static CoopFight::LearnView v;
        u16 wants = 0;
        bool open;
        {
            Lock l(s_mutex);
            static bool was = false;
            open = s_forget.State() != Forget::F_OFF && s_learnAt < s_extra.misses;
            int slot = -1;
            if (open && was) for (const auto &k : kPad) if ((pressed & k.key) && s_forget.Press(k.pad, slot)) { s_forgot = slot; break; }
            was = open;
            open = open && s_forget.State() != Forget::F_OFF;
            if (open) { f = s_forget; v = s_learnView; wants = s_extra.miss[s_learnAt].move; }
        }
        if (open) { DrawForget(top, f, v, wants); return true; }
    }
    {
        static CoopFight::Gain g[TEAM_MAX];
        int n = 0;
        bool healed = false;
        {
            Lock l(s_mutex);
            if (s_nGains && now - s_gainsAt < 8000) { n = s_nGains; healed = s_healed; memcpy(g, s_gains, sizeof(g)); }
            else s_nGains = 0;
        }
        if (n) { DrawGains(top, g, n, healed); return true; }
    }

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
                        s_out.Clear(); s_blobTo = o.to; s_giveTeam = true;
                        if (warp) {
                            s_target = s_hostSpot; s_tripHost = o.to; s_tripHome = false; s_tripStay = false;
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
            } else if (s_storyAsk == SA_OPEN && s_canJoin) {        // Arenasieg passt, aber die Spielstaende sind verschieden
                static u32 shownId = 0;
                if (shownId != s_storyIn.id) shownId = s_storyIn.id;        // erst ab dem zweiten Bild zaehlt eine Taste
                else if (pressed & Key::Start) s_storyAsk = SA_YES;
                else if (pressed & Key::L) s_storyAsk = SA_NO;
                if (s_storyOthers) snprintf(a, sizeof(a), "%s uebernehmen? Handlung ist an %d Stellen anders", s_storyIn.kind == WIN_GYM ? "Orden" : "Sieg", s_storyOthers);
                else snprintf(a, sizeof(a), "Orden noch einmal uebernehmen?");
                snprintf(b, sizeof(b), "START: Ja     L: Nein, selbst kaempfen");
                edge = Color(255, 122, 89);
                lSince = 0;
            } else if (s_trip == T_READY) {
                snprintf(a, sizeof(a), s_tripStay ? "Karte wird neu geladen: bleib kurz stehen" : "Teleport: bleib kurz stehen");
            } else if (s_trip == T_NONE && s_home.ok && s_canJoin && (down & Key::L)) {   // zurueck
                if (!lSince) lSince = now;
                else if (now - lSince >= 1500) {
                    lSince = 0;
                    s_target = s_home; s_tripHome = true; s_tripStay = false; s_trip = T_READY; s_tripAt = now;
                } else snprintf(a, sizeof(a), "L halten: zurueck zu deinem Ort");
            } else lSince = 0;
        }
        if (!a[0] && hurry) { snprintf(a, sizeof(a), "Noch %d s, dann waehlt die KI", left); edge = Color(255, 122, 89); }
        if (!a[0] && s_guestFight && !CoopMirror::Playing()) snprintf(a, sizeof(a), CoopMirror::Active() ? "Kampf wird geladen: bleib kurz stehen" : "Doppelkampf laeuft, gleich bist du dran");
        if (!a[0] && CoopFight::Choosing(left)) snprintf(a, sizeof(a), "%s ist dran ... %d s", s_partnerName, left);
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
