/*
 * Coop.hpp - Koop-Trainerkaempfe (anhalten, fragen, zum Host holen). Ablauf in CoopLogic.hpp.
 * Haengt sich an EventBattleCall::Update (0x3DAF30). In dessen Zustand 0 hat der Kampf noch nichts geladen;
 * dort heisst Rueckgabe 0 "naechstes Bild wieder", genau wie es das Spiel selbst macht.
 */
#pragma once
#include <CTRPluginFramework.hpp>
#include "Protocol.hpp"

namespace Coop {

bool Install();                                           // nach GameHook::Install()
bool OnPacket(const PlayerPacket &p, const char *name, u64 now);   // true = war ein Koop-Paket
void OnLeave(u8 id);
void OnSessionLost();
void Tick(u64 now, bool canJoin);                         // Netz-Thread
// Spiel-Thread, einmal je Bild vor GameSystem_Update. true = gleich wird die Karte gewechselt: erst eigene Modelle weg,
// dann Warp(gs). free = Spieler laeuft frei herum und kein Ereignis ist aktiv.
bool GameFrame(bool free, u16 zone, u64 now);
void Warp(u32 gs);
// Spiel-Thread, nur wenn der Spieler frei herumlaeuft. true = gleich beginnt eine Entwicklung: erst eigene Modelle weg, dann Evolve
bool GrowFrame(u32 gs, u64 now);
void Evolve(u32 gs);
// Gast, ebenso: true = der Kampf des Hosts ist da und kann beginnen: erst eigene Modelle weg, dann Watch
bool WatchFrame(u64 now);
void Watch(u32 gs);
void ShareFrame(u32 gs, u32 gm, u32 mmm, bool free, u64 now);   // Spiel-Thread, auf der Karte: besiegte Trainer und Arenasiege
void FightFrame(u32 gs);                                  // Spiel-Thread, jedes Bild (auch im Kampf)
bool Draw(const CTRPluginFramework::Screen &top, u64 now); // oberer Bildschirm; liest auch die Tasten
bool DrawBottom(const CTRPluginFramework::Screen &bottom); // Auswahl des Gastes, waehrend oben das Kampfbild laeuft

} // namespace Coop
