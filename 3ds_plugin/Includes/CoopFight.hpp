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
bool ReadTeam(u32 gs, Coop::Team &t);                        // Spiel-Thread: die ersten 3 kampffaehigen Pokemon
Built Build(u32 ev, u32 gs, const Coop::Team *team, const char *name);   // Spiel-Thread, Kampf-Zustand 0

void Begin(u32 ev);                                          // ab jetzt laeuft ein Partnerkampf
bool Running();
void End();
void HookBattleModule();                                     // Spiel-Thread, jedes Bild waehrend des Kampfs
void OnChoice(const Coop::Choice &c);                        // Netz-Thread
bool Choosing(int &secondsLeft);                             // Host: der Mitspieler waehlt gerade

} // namespace CoopFight

// Von Coop.cpp
namespace Coop {
bool SendBlob(u8 kind, const void *data);                    // an den Mitspieler
bool FighterHere();                                          // Mitspieler noch verbunden
}
