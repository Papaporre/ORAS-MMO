/*
 * CoopKeys.hpp - Eingabe des Spiels sperren, solange der Gast im Kampffenster waehlt
 * Das Spiel liest Knoepfe, Steuerkreuz, Schiebepad und Touchscreen ueber je eine Funktion ein (gfl2::ui, Tabellen in rodata).
 * Gesperrt melden sie "nichts gedrueckt"; das Plugin selbst liest die Tasten direkt und merkt davon nichts.
 */
#pragma once
#include <3ds.h>

namespace CoopKeys {
bool Install();                       // einmal beim Start; false = Spielversion passt nicht
void Set(bool locked);
bool Locked();
void Pulse(bool on);                   // alle 1,2 s kurz A druecken (Kampfbild: Texte und Fenster laufen von selbst weiter)
}
