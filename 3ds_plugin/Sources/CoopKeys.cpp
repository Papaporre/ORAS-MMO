#include "CoopKeys.hpp"
#include "GameAddr.hpp"
#include "Log.hpp"
#include "SafePatch.hpp"

namespace CoopKeys {

typedef void (*ReadFn)(u32 self, u8 *out);
struct Dev { u32 slot; u8 size; u32 sig[4]; const char *name; };
static const int N = 4;
static const Dev kDev[N] = {                                  // Eintrag 3 der Tabelle; Groesse der Rohdaten
    { 0x005DD578 + 0xC, 4, { 0xE3A02000, 0xE5812000, 0xE5903008, 0xE5933000 }, "Knoepfe" },
    { 0x005DD5D4 + 0xC, 8, { 0xE5902008, 0xEDDF0A30, 0xED9F1A30, 0xED9F0A30 }, "Steuerkreuz" },
    { 0x005DD734 + 0xC, 8, { 0xE92D4070, 0xE1A04000, 0xE1A05001, 0xE1C400D4 }, "Schiebepad" },
    { 0x005DD65C + 0xC, 6, { 0xE5902008, 0xE1D220B0, 0xE1C120B0, 0xE5902008 }, "Touchscreen" },
};
static ReadFn s_orig[N];
static volatile bool s_locked = false, s_pulse = false;
static const u8 GAME_A = 0x10;                                // so nennt das Spiel den Knopf A

template <int I> static void Read(u32 self, u8 *out) {
    s_orig[I](self, out);
    if (s_locked) for (int i = 0; i < kDev[I].size; i++) out[i] = 0;
    if (I == 0 && s_pulse && osGetTime() % 1200 < 120) out[0] |= GAME_A;
}
static const ReadFn kMine[N] = { Read<0>, Read<1>, Read<2>, Read<3> };

bool Install() {
    u32 fn[N];
    for (int i = 0; i < N; i++) {                             // erst alle pruefen, dann alle umhaengen
        fn[i] = CTRPluginFramework::Process::CheckAddress(kDev[i].slot & ~0xFFFu, MEMPERM_READ) ? *(volatile u32 *)kDev[i].slot : 0;
        if (!fn[i] || !GameAddr::Match(fn[i], kDev[i].sig, 4)) { Log::Write("koop: Tastensperre aus, %s passt nicht", kDev[i].name); return false; }
    }
    bool ok = true;
    for (int i = 0; i < N; i++) {
        s_orig[i] = (ReadFn)fn[i];
        __sync_synchronize();
        ok &= SafePatch::Code32(kDev[i].slot, (u32)kMine[i]) && *(volatile u32 *)kDev[i].slot == (u32)kMine[i];
    }
    Log::Write("koop: Tastensperre %s", ok ? "bereit" : "unvollstaendig");
    return ok;
}

void Set(bool locked) { s_locked = locked; }
bool Locked() { return s_locked; }
void Pulse(bool on) { s_pulse = on; }

} // namespace CoopKeys
