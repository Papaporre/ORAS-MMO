/*
 * CoopStoryGame.hpp - Arenasieg und Handlung: Spielstand lesen und eintragen (Spiel-Thread). Logik in CoopStory.hpp
 */
#pragma once
#include <3ds.h>
#include "CoopStory.hpp"

namespace CoopStory {

bool Resolve();                                              // Funktionen des Spiels pruefen; false = Arenasiege werden nicht geteilt
bool Ready();
bool StoryReady();                                           // auch Kaempfe der Handlung (braucht drei Funktionen mehr)
bool Read(u32 gm, Coop::Shot &s);                            // false = Spielstand (gerade) nicht lesbar
int  Badges(u32 gm);                                         // -1 = nicht lesbar
// Alles oder nichts. me = eben gelesener eigener Stand, zu dem JudgeWin V_OK oder V_ASK gesagt hat
Coop::Verdict Apply(u32 gs, const Coop::StoryWin &w, const Coop::Shot &me);

} // namespace CoopStory
