/*
 * CoopMirror.hpp - gemeinsames Kampfbild: der Gast sieht den Kampf des Hosts in seinem eigenen Spiel
 *
 * Das Spiel kann Kampfvideos abspielen: es rechnet den Kampf aus Teams, Startwert des Zufalls und den Eingaben noch einmal.
 * Der Host schickt genau das, die Eingaben Runde fuer Runde in dem Moment, in dem das Spiel sie fuer ein Video aufzeichnen
 * wuerde. Beim Gast laeuft derselbe Kampf im Wiedergabe-Modus (Vorbereitung +0x4B = 1) und wartet, wo noch nichts da ist.
 * Nach jeder Eingabe-Runde wird verglichen (Zufall, KP, AP). Weicht etwas ab, endet nur das Bild beim Gast; der Kampf des
 * Hosts und das Auswahlfenster laufen weiter wie ohne Kampfbild. Der Spielstand des Gastes wird nicht angefasst: das Ergebnis
 * bekommt er wie bisher ueber CoopFight::Apply.
 */
#pragma once
#include <3ds.h>
#include "CoopWire.hpp"

namespace CoopMirror {

bool Resolve();                                              // nach CoopFight::Resolve()

// ---- Host (Spiel-Thread)
bool HostSend(u32 ev, const Coop::Team &team, const char *name);       // nach CoopFight::Build() == PARTNER; false = ohne Kampfbild
bool HookTeach(u32 base);
void HostModule(u32 base);                                   // Kampfmodul ist da
void HostFrame();
void HostEnd();

// ---- Gast
void OnBlob(u8 kind, const u8 *d);                           // Netz-Thread
void HostDone();                                             // Netz-Thread: beim Host ist der Kampf vorbei
void Lost();                                                 // Verbindung weg
bool WantStart(u64 now);                                     // alles da? (nur fragen, wenn der Spieler frei steht)
bool Start(u32 gs, const Coop::Team &own);                   // Spiel-Thread; vorher eigene Modelle entfernen
bool IsEvent(u32 ev);
bool Finish(u32 ev, u32 gs);                                 // vor Update: true = Kampf vorbei, das Spiel nicht auswerten lassen
void After(u32 ev, bool gone);                               // nach Update; gone = Ereignis ist fertig
void GuestFrame();                                           // jedes Bild
bool Active();                                               // wird geladen oder laeuft
bool Playing();                                              // Ereignis laeuft
bool Watching();                                             // der Kampf wird hier nachgerechnet
bool HasMenu();                                              // Auswahl laeuft ueber das echte Kampfmenue
bool KeysOurs();                                             // Tasten gehoeren dem Plugin (nicht, solange das Menue offen ist)
bool SawAll();                                               // letzter Kampf wurde bis zum Ende gezeigt
bool Behind();                                               // zeigt noch, was schon passiert ist: mit der Auswahl warten

} // namespace CoopMirror
