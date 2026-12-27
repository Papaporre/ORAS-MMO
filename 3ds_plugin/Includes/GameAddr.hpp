/*
 * GameAddr.hpp - Adressen fuer Omega Rubin und Alpha Saphir v1.0
 * Die Notizen des Projekts stammen aus Omega Rubin. In Alpha Saphir liegt der hintere Teil von code.bin 8 Bytes frueher
 * (geprueft am 27.12.2026: ab spaetestens 0x3D5EC8 -8, bis 0x33A4D4 gleich; Daten und DllField gleich). Wer dort die
 * Adressen aus Omega Rubin aufruft, springt mitten in eine Funktion: das Spiel haengt, sobald ein Freund erscheint.
 */
#pragma once
#include <3ds.h>
#include <CTRPluginFramework.hpp>

namespace GameAddr {

inline bool Match(u32 addr, const u32 *sig, int n) {
    if ((addr & 3) || !CTRPluginFramework::Process::CheckAddress(addr & ~0xFFFu, MEMPERM_READ) ||
        !CTRPluginFramework::Process::CheckAddress((addr + n * 4 - 1) & ~0xFFFu, MEMPERM_READ)) return false;
    for (int i = 0; i < n; i++) if (sig[i] && *(volatile u32 *)(addr + i * 4) != sig[i]) return false;   // 0 = haengt vom Ort ab
    return true;
}

// 0 = Omega Rubin, 8 = Alpha Saphir, -1 = unbekannt. Erkannt am Code selbst, nicht am Titel.
inline int Shift() {
    static int s = -2;
    if (s == -2) {
        static const u32 kGet[3] = { 0xE59F2084, 0xE92D0070, 0xE19230B0 };     // MM*(MMM*, u16)
        s = Match(0x004E3674, kGet, 3) ? 0 : Match(0x004E3674 - 8, kGet, 3) ? 8 : -1;
    }
    return s;
}

// Zieladresse eines noch nicht geladenen Import-Stubs
inline u32 RoUnresolved() { return 0x0050DDA8u - (Shift() == 8 ? 8u : 0u); }

// Sucht eine Funktion in der Naehe (+-0x40) an ihren ersten Woertern. 0 = nicht (eindeutig) gefunden.
inline u32 Find(u32 around, const u32 *sig, int n) {
    u32 hit = 0;
    for (u32 a = around - 0x40; a <= around + 0x40; a += 4)
        if (Match(a, sig, n)) { if (hit) return 0; hit = a; }
    return hit;
}

} // namespace GameAddr
