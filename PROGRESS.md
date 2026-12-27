# Stand Beitrag CloudCompare (Branch `claude/weekly`)

Diese Datei gehört nicht in einen Pull Request.

## Lauf vom 27.12.2026

**Erledigt: Paket 1, Auto-Save für .bin**
- Neue Klasse `qCC/ccAutoSave.h/.cpp`, Dialog `qCC/ui_templates/autoSaveSettingsDlg.ui`, Menü File > Auto-save settings. Standard: aus.
- Eine einzige Datei `CloudCompare_autosave.bin`. Geschrieben wird in `CloudCompare_autosave.bin.tmp`, danach ersetzt ein Rename die alte Datei. Wechselt der Ordner, wird die Datei im alten Ordner nach dem Speichern gelöscht.
- Einstellbar: Intervall (Standard 10 min), Ordner, Obergrenze (Standard 100 Mio. Punkte).
- Speichert nur bei Änderungen. Als Änderung gilt jede ausgelöste Menü- oder Toolbar-Aktion oder ein veränderter Zustand des DB-Baums (Stichprobe von rund 1000 Punkten pro Wolke).
- Wartet 10 s und versucht es erneut, solange ein Dialog, ein Werkzeug, eine Berechnung mit Fortschrittsanzeige oder eine Mausaktion läuft.
- Nach einem Absturz bietet CloudCompare beim Start an, die Datei zu öffnen.
- Läuft CloudCompare zweimal, speichert nur die erste Instanz.

**Abweichung von der Vorgabe:** nutzt `BinFilter::SaveFileV2` direkt statt der Routine von Save project. Die öffnet einen Dateidialog und zeigt Fehler als Fenster. Der Inhalt der Datei ist derselbe.

**Gebaut:** ja (Linux, Qt 6.4.2, ohne Plugins ausser QCORE_IO). clang-format 18 ohne Befund für die geänderten C++-Dateien.

**Getestet unter Linux (xvfb):** Speichern nach Intervall, kein Speichern ohne Änderung, Speichern nach Änderung, Wiederherstellung nach `kill -9`, zweite Instanz, Ordnerwechsel, blockierte temporäre Datei und volle Festplatte (alte Sicherung blieb bei blockierter Datei unverändert), Obergrenze, normales Beenden, Standard aus, offenes Segmentierwerkzeug (gespeichert wird erst danach).

**Nicht getestet:** macOS, Windows, sehr grosse Szenen, Netzlaufwerke, laufende Berechnung beim Ablauf des Intervalls, manuelles Save project mit eingeschaltetem Auto-Save.

**CI:** Windows-Build in Ordnung. Linux-Build um 13:40 noch am Laufen. macOS-Build und macOS package brachen ab, bevor sie begannen: GitHub hatte keinen freien macOS-Rechner (kein Fehler im Code). macOS package (Lauf 52107563170) um 13:41 neu gestartet. Im nächsten Lauf zuerst prüfen.

## Offene Punkte
- Die Oberfläche steht während des Speicherns still. Dauer bei grossen Wolken auf dem Mac messen, Obergrenze danach anpassen.
- Eine Änderung nur im Properties-Fenster (z. B. Farbskala) wird nicht in jedem Fall erkannt.
- Übersetzungen (.ts) fehlen für die neuen Texte.

## Mac-Test diese Woche
1. File > Auto-save settings öffnen, einschalten, Intervall 1 min, OK. Der Eintrag muss im Menü File stehen, nicht im Menü CloudCompare.
2. Wolke laden, gut eine Minute warten. Die Konsole meldet «[Auto-save] File … saved».
3. Eine weitere Minute nichts tun: keine neue Meldung. Dann die Wolke einfärben (Edit > Colors): nach spätestens einer Minute wird wieder gespeichert.
4. CloudCompare über «Sofort beenden» (Cmd-Alt-Esc) schliessen und neu starten. Der Hinweis auf die Auto-Save-Datei erscheint, «Yes» lädt sie.
5. Mit einer grossen Wolke (20–100 Mio. Punkte) wiederholen und die Sekunden aus der Konsolenmeldung notieren.
6. Segmentierwerkzeug offen lassen, bis das Intervall abläuft. Gespeichert wird erst nach dem Schliessen.

## Rückmeldung Mac
(hier eintragen)

## Nächstes Paket
**1b. Auto-Save stört weniger (von Dennis am 27.12.2026 freigegeben, vor Paket 2)**
- Schritt 1: Erst speichern, wenn seit rund 20 s keine Maus- oder Tastatureingabe kam (Dauer einstellbar). Ohne Pause nach einer Höchstwartezeit trotzdem speichern, damit die Sicherung nicht ausbleibt.
- Schritt 2, nur falls der Mac-Test (Punkt 5) lange Speicherzeiten zeigt: Szene im Speicher kopieren bzw. serialisieren, dann im Hintergrund auf die Festplatte schreiben. Braucht etwa die Szenengrösse nochmals als freien RAM; reicht er nicht, gilt Schritt 1. `BinFilter::SaveFileV2` und `toFile` schreiben heute direkt in eine `QFile`.
- Nicht machen: die laufende Szene ohne Kopie im Hintergrund speichern. Die Daten sind nicht gesperrt, eine Änderung während des Schreibens kann die Datei beschädigen oder zum Absturz führen.

## Danach
2\. qAnimation, Teil A: Spline-Interpolation der Viewports (Catmull-Rom), Rotation per Slerp, Zoom/FOV. Danach Easing und gleichmässige Geschwindigkeit. Pakete 3, 4, 4b und 5 folgen.
