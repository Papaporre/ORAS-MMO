/*
 * CoopFight.hpp - Koop-Doppelkampf im Spiel des Hosts
 *
 * Build() baut einen fertig vorbereiteten Trainerkampf um, bevor das Spiel ihn startet:
 *  - mit Mitspieler: Partnerkampf (wie im Spiel mit Troy): Host + Mitspieler gegen das aufgeteilte Trainer-Team
 *  - allein: normaler Doppelkampf, wenn der Host zwei kampffaehige Pokemon hat
 * Der Mitspieler ist fuer das Spiel ein KI-Partner. AiHook ersetzt dessen Entscheidung durch die Auswahl des Mitspielers;
 * antwortet er nicht, entscheidet wieder die KI. So kann der Kampf nie haengen bleiben.
 * Adressen: Alpha Saphir v1.0, vor Gebrauch an den ersten Woertern geprueft (GameAddr); DllBattle.cro ebenso.
 */
#pragma once
#include <3ds.h>
#include "CoopWire.hpp"

namespace CoopFight {

enum Built { UNCHANGED = 0, DOUBLE, PARTNER };

bool Resolve();                                              // einmal beim Start; false = Spielversion passt nicht
void Species(u32 gs, u16 out[6]);                            // Spiel-Thread: Arten im eigenen Team ohne Eier, Rest 0
bool ReadTeam(u32 gs, Coop::Team &t);                        // Spiel-Thread: die ersten 3 kampffaehigen Pokemon
Built Build(u32 ev, u32 gs, const Coop::Team *team, const char *name);   // Spiel-Thread, Kampf-Zustand 0

void Begin(u32 ev);                                          // ab jetzt laeuft ein Partnerkampf
bool Running();
void End();
void HookBattleModule();                                     // Spiel-Thread, jedes Bild waehrend des Kampfs
void OnChoice(const Coop::Choice &c);                        // Netz-Thread
void OnAction(const Coop::Action &a);                        // ebenso, aus dem echten Kampfmenue
bool Choosing(int &secondsLeft);                             // Host: der Mitspieler waehlt gerade

// Gast, Spiel-Thread: Ergebnis des Kampfs auf das eigene Team anwenden (EP, Fleisspunkte, Level, neue Attacken, KP, AP, Status)
struct Gain { u16 species, learned, missed; u32 exp; u8 from, to, hp; };   // learned/missed: Attacke, 0 = keine
struct Ref { u32 key; u8 slot; };                            // Pokemon im eigenen Team: Verschluesselungszahl + Platz
struct Missed { Ref mon; u16 move; };                        // wollte gelernt werden, aber alle vier Plaetze sind voll
struct Extra { int misses; Missed miss[8]; int grown; Ref grownMon[Coop::TEAM_MAX]; bool healed; };
int  Apply(u32 gs, const Coop::Outcome &r, Gain *out, Extra &x);           // Anzahl der Eintraege in out (hoechstens TEAM_MAX)

struct LearnView { u16 species; u8 level; u16 move[Coop::MOVES]; };
bool AskForget(u32 gs, const Missed &m, LearnView &v);        // true = der Spieler muss waehlen (freier Platz wird gleich genutzt)
void Learn(u32 gs, const Missed &m, int slot);
bool CanEvolve(u32 gs, const Ref *mons, int n);
void Evolve(u32 gs, const Ref *mons, int n);                 // startet das Ereignis; vorher eigene Modelle entfernen

// Fuer CoopMirror: gepruefte Funktionen des Spiels und das Kampfmodul
struct Native { u32 heap, make, free, partyNew, partyFree, trNew, trClass, trLoad, pkSave, pkLoad, move, setMove, push, itemInfo; };
bool GetNative(Native &n);
u32  BattleModule();                                         // 0 = noch nicht geladen (oder unbekannt)
bool HookLiveExp(u32 base);                                  // EP auch fuer Teilnehmer 2 sofort; bei Host und Gast genau gleich
bool Jump(u32 at, u32 to, u32 &go);                          // Sprung an einen Funktionsanfang; go = dahinter weiter
void PutName(u32 str, const char *name);
int  Pals(const u8 *&index);                                 // Host: welche der geschickten Pokemon mitkaempfen
void SlowMode(bool on);                                      // Host: mehr Bedenkzeit, der Mitspieler sieht den Kampf mit

} // namespace CoopFight

// Von Coop.cpp
namespace Coop {
bool SendBlob(u8 kind, const void *data);                    // an den Mitspieler
bool SendAction(u32 act, bool must);                         // Gast: Auswahl zur offenen Frage des Hosts; false = keine offen
bool FighterHere();                                          // Mitspieler noch verbunden
}
