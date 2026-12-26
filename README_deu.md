<!-- =============================================================================
SYNWAVE-CONTROL
Copyright (C) JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
GPL-3.0-or-later - see LICENSE
============================================================================= -->

<p align="center">
  <img src="images/SYNWAVE_BANNER.svg" alt="SYNWAVE-CONTROL banner" width="100%">
</p>

# SYNWAVE-CONTROL

<p align="center">
  <a href="README.md">English</a> |
  <a href="README_spa.md">Español</a> |
  <b>Deutsch</b> |
  <a href="README_fra.md">Français</a> |
  <a href="README_ita.md">Italiano</a> |
  <a href="README_jpn.md">日本語</a> |
  <a href="README_zho.md">简体中文</a> |
  <a href="README_por.md">Português</a>
</p>

**Die Grenze zwischen Diensten und Hardware: Abstraktion, Treiber und Überwachung.**

<p align="center">
  <img src="https://img.shields.io/badge/License-GPL%203.0--or--later-D90429.svg" alt="GPL-3.0-or-later">
  <img src="https://img.shields.io/badge/Language-C%2B%2B20-5E656E.svg" alt="Language: C++20">
  <img src="https://img.shields.io/badge/Version-0.0.7-D90429.svg" alt="Version: 0.0.7">
  <img src="https://img.shields.io/badge/Maturity-functional-0B0B0D.svg" alt="Maturity: functional">
</p>

---

**Ehrlicher Stand:** Dieses Repository ist in einer frühen Phase. Umgesetzt ist nur, was unten aufgeführt ist, und nichts lief auf echter SYNWAVE-Hardware.

---

## 📋 Auf einen Blick

| | |
|---|---|
| Version | `0.0.7` |
| Reifegrad | Funktionsfähig |
| Technik | C++20 |
| Ziel | Linux auf dem Rechenmodul |
| Lizenz | GPL-3.0-or-later |
| Tests | 34 (`ctest`) |

## 📡 Worum es geht

Die Grenze zwischen Diensten und Hardware: Abstraktion, Treiber und Überwachung.

SYNWAVE ist ein Projekt für einen digitalen FM- (87-108 MHz) und DAB-Sender und -Steuersender (174-230 MHz) mit HF-Kleinsignalausgang für externe Verstärker. Es sind Entwurfsziele, keine Messwerte.

## 🧩 Architektur

<p align="center">
  <img src="images/architecture.svg" alt="Architektur" width="100%">
</p>

Dienste erreichen Geräte nur darüber. Jeder Treiber hat ein simuliertes Gegenstück, weil die Hardware noch nicht existiert.

### Host-Zwilling und Supervisor (nur Simulation)

- `control_config.hpp` hält jeden abgestimmten Wert (Latenzen, Zeitlimits, Wiederholungen, Temperaturgrenzen, Stufenreihenfolgen, den Startwert) und liest ihn aus einer `Schlüssel = Wert`-Datei; `tests/control_defaults.cfg` ist die Referenzdatei. Ein unbekannter Schlüssel, ein fehlerhafter Wert oder widersprüchliche Grenzen werden abgelehnt.
- `transmitter_twin.hpp` ist ein deterministischer Zwilling: drei Leistungsstufen (Versorgung, Erreger, Leistungsverstärker) mit Schaltlatenz, die FPGA-Verbindung, die das HF stummschaltet, ein Lebenszeichen, eine Verriegelung und ein Temperatursensor. Ein Prüfstand speist Fehler ein: Ausfall des Lebenszeichens, offene Verriegelung, Sensorausfall, hängender oder außerhalb des Bereichs liegender Messwert, Kühlungsausfall und Stufen, die nicht starten. Der Zwilling zählt jede außer der Reihe geschaltete Stufe, statt sie zu verbergen.
- `supervisor.hpp` fährt die Stufen in der konfigurierten Reihenfolge hoch und herunter und hält das HF stumm, sobald etwas, worauf es sich stützt, in Zweifel steht. Auf Sendung zu gehen braucht zwei Befehle, erst scharfschalten, dann aktivieren, und eine verschwundene Ursache gibt die HF nie zurück. Ein nicht verfügbarer Messwert wird nie als Null gelesen.

Von den Host-Tests abgedeckte Szenarien: Start, Scharfschalten und Aktivierung, HF-Sperre mit Hysterese, Verriegelung (laufend und beim Start), verlorene und kurz unterbrochene Telemetrie, Sensorausfall (kurz und lang), hängender und außerhalb des Bereichs liegender Sensor, Kühlungsausfall, Startwiederholungen und ihre Grenze, eine Stufe langsamer als ihr Zeitlimit, die Reihenfolge des Stopps, abgelehnte Starts und Wiederholbarkeit aus einem Startwert. Nichts davon ist auf Hardware gelaufen.

## 🔧 Was heute vorhanden ist

Eine Geräteschnittstelle und eine simulierte FPGA-Verbindung, die stumm startet, auf Anforderung stummgeschaltet werden kann, bei Reset oder fehlendem Lebenszeichen wieder verstummt und meldet, ob ihr Lebenszeichen aktiv ist. Ein Host-Zwilling des Senders (drei Leistungsstufen mit Latenz, Lebenszeichen, Verriegelung, Temperatursensor und einspeisbaren Fehlern) mit einem Überwacher, der ihn in konfigurierter Reihenfolge startet, stummschaltet und stoppt. Eine streng gelesene Konfigurationsdatei (unbekannte Schlüssel und widersprüchliche Grenzwerte werden abgelehnt) und deterministische Szenarien mit festem Seed. Nur Simulation, mit Tests. Der Überwacher hebt die HF-Stummschaltung nie von selbst auf. Er nimmt einen Stummschaltbefehl an, auch über einen lokalen Linux-Socket, der nur bei entsprechender Konfiguration existiert und den ein simuliertes Supervisor-Programm bedient, und er hat eine langsame Nachführung des Referenzoszillators, die standardmäßig aus ist und sich erst einschalten lässt, wenn ihre Werte festgelegt sind. In derselben Simulation gibt es Schutzfunktionen für den Leistungsverstärker, seine Versorgung und die HF-Messung, eine durch drei Messwerte bestätigte Stummschaltung, die Regel der externen Referenz mit Freilauf, eine standardmäßig abgeschaltete Wiederanlaufprüfung und eine rein lesende Prüfung der Steuerregister. Ohne Schutz oder Grenzwerte startet der Supervisor keine Leistungsstufe. Ein simulierter Supervisor hat die Senderzustände, mit Scharfschalten und Aktivieren als zwei getrennten Befehlen; auch er läuft nur in Simulation. Dazu kommt ein simuliertes Verzeichnis der Knoten des Geräts, ohne Weg zur HF.

Der simulierte Supervisor kann außerdem nach einem Netzausfall das Wiederanlaufen anbieten (aus, solange nicht eingeschaltet), ein Reservegerät über das Netzwerk überwachen und in einer Blackbox die letzte Minute vor einem verriegelten Fehler festhalten. Nichts davon schaltet scharf oder gibt HF frei.

Ebenfalls nur auf einem Rechner simuliert: die Host-Seite des CAN-Busses, die I2C-Regeln der Trägerplatine, Meldungen zwischen zwei Geräten und ein Verbindungsprogramm, mit dem der Supervisor gegen den simulierten FPGA läuft. Der Supervisor schaltet das Gerät stumm, wenn das Wandlermodul zu heiß ist oder nicht gelesen werden kann. Ein Gerät, das nie eine Zeitreferenz hatte, darf mit einem Alarm scharfgeschaltet werden; eine ab Werk ausgeschaltete Option verweigert das.

## 📊 Projektstatus

| Punkt | Stand |
|---|---|
| Struktur, Tests und CI | 🟡 |
| Funktionen | 🟡 |
| Prüfung auf echter Hardware | 🔴 |

🟡 begonnen, 💡 geplant, 🔴 nicht erfolgt.

## 📂 Aufbau des Repositorys

```text
SYNWAVE-CONTROL/
├── .github/
│       # Workflows und Vorlagen
├── docs/
│       # Dokumentation und Grafikquellen
├── images/
│       # Banner, Symbol und Grafiken
├── include/
│       # Öffentliche Header
├── tests/
│       # Tests
├── tools/
│       # Werkzeuge und Prüfskript
├── README.md, README_deu.md, README_fra.md, README_ita.md
│   README_jpn.md, README_por.md, README_spa.md, README_zho.md
│       # Dieses Dokument in acht Sprachen
├── CODE_OF_CONDUCT.md, CONTRIBUTING.md, SECURITY.md
│   SUPPORT.md
│       # Mitarbeit, Verhalten, Sicherheit und Support
├── .gitattributes, .gitignore
│       # Git-Einstellungen
├── CMakeLists.txt
│       # Build-Konfiguration
├── build-test.bat, build-test.sh, build.bat, build.sh
│   test.bat, test.sh
│       # Startskripte für Bauen, Testen und Ausführen
├── CHANGELOG.md
│       # Änderungsverlauf
├── LICENSE
│       # Lizenztext
└── synwave.project.json
        # Projektmanifest
```

<p align="center">
  <img src="images/repository-structure.svg" alt="Aufbau des Repositorys" width="100%">
</p>

## 🚀 Erste Schritte

Prüfen Sie das Repository, dann bauen und testen Sie es. Builds laufen auch in GitHub Actions.

```bash
python tools/synwave_ci_validate.py
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build --config Debug
ctest --test-dir build -C Debug --output-on-failure
```

## 🛡️ Sicherheit

Standardmäßig wird nichts gesendet. Scharfschalten ist vom Konfigurieren getrennt, die unabhängige Hardware-HF-Sperre hat das letzte Wort, und ein veralteter oder fehlender Wert ist unbekannt, nie gültig. Senden erfordert in den meisten Ländern eine Lizenz.

## 🔗 Verwandte Repositorys

**SYNWAVE** besteht aus unabhängigen Repositorys. Jedes hat seine eigene Version, eigene Tests und ein eigenes README; das ist die ganze Familie:

* **[SYNWAVE-CORE](https://github.com/JuanenRac/SYNWAVE-CORE)** - Das gemeinsame Modell von SYNWAVE: die Verträge und Definitionen, auf denen die anderen Repositorys aufbauen.
* **[SYNWAVE-DOCS](https://github.com/JuanenRac/SYNWAVE-DOCS)** - Die öffentliche Dokumentation von SYNWAVE und die Werkzeuge, die die Marke zeichnen und die README-Dateien aller Repositorys schreiben.
* **[SYNWAVE-SERVER](https://github.com/JuanenRac/SYNWAVE-SERVER)** - Der Server von SYNWAVE: der einzige Ansprechpunkt der Clients für API, Zustand und Orchestrierung.
* **[SYNWAVE-STUDIO](https://github.com/JuanenRac/SYNWAVE-STUDIO)** - Die Webanwendung, um SYNWAVE von einem Computer aus zu konfigurieren und zu bedienen.
* **[SYNWAVE-HMI](https://github.com/JuanenRac/SYNWAVE-HMI)** - Die lokale Bedienkonsole des Geräts auf einem ESP32-P4-Touchdisplay.
* **[SYNWAVE-ANDROID](https://github.com/JuanenRac/SYNWAVE-ANDROID)** - Die Android-App, um SYNWAVE vom Telefon oder Tablet aus zu überwachen und zu steuern.
* **[SYNWAVE-IOS](https://github.com/JuanenRac/SYNWAVE-IOS)** - Die iPhone-App, um SYNWAVE zu überwachen und zu steuern, eine Portierung der Android-App.
* **[SYNWAVE-WATCH-ANDROID](https://github.com/JuanenRac/SYNWAVE-WATCH-ANDROID)** - Die Wear-OS-App für Warnungen und eine kurze Statusübersicht am Handgelenk.
* **[SYNWAVE-MEDIA](https://github.com/JuanenRac/SYNWAVE-MEDIA)** - Medieneingang: Quellen, Puffer, Resampling und Metadaten vor der Codierung.
* **[SYNWAVE-ENCODER](https://github.com/JuanenRac/SYNWAVE-ENCODER)** - Die projekteigenen Codierungs-Engines von SYNWAVE.
* **[SYNWAVE-MUX](https://github.com/JuanenRac/SYNWAVE-MUX)** - Multiplexing je nach Rundfunkstandard, für FM und DAB.
* **[SYNWAVE-BROADCAST](https://github.com/JuanenRac/SYNWAVE-BROADCAST)** - Planung und Koordination der ausgestrahlten Dienste: Profile, Kontinuität und Ausfallumschaltung.
* **SYNWAVE-CONTROL** (dieses Repository) - Die Grenze zwischen Diensten und Hardware: Abstraktion, Treiber und Überwachung.
* **[SYNWAVE-FPGA](https://github.com/JuanenRac/SYNWAVE-FPGA)** - Das FPGA-Design: der Echtzeitteil des Signalwegs und seine Schutzlogik.
* **[SYNWAVE-RF](https://github.com/JuanenRac/SYNWAVE-RF)** - HF-Steuerung: Profile, Sendefreigabe, Kalibrierdaten und Telemetrie.
* **[SYNWAVE-RF-ANALYZER](https://github.com/JuanenRac/SYNWAVE-RF-ANALYZER)** - Erfassung und Messung an einer ausgekoppelten Probe des Ausgangssignals.
* **[SYNWAVE-HARDWARE](https://github.com/JuanenRac/SYNWAVE-HARDWARE)** - Die Entwurfsdateien der Trägerplatine: Wandler, Takte, HF-Kleinsignal und Verriegelung.
* **[SYNWAVE-PA](https://github.com/JuanenRac/SYNWAVE-PA)** - Der Entwurf getrennter FM- und DAB-Endstufen mit Filtern und Kühlung.
* **[SYNWAVE-POWER](https://github.com/JuanenRac/SYNWAVE-POWER)** - Der Entwurf von Stromversorgung, Gleichstromverteilung, Schutz und Einschaltreihenfolge.
* **[SYNWAVE-FIRMWARE](https://github.com/JuanenRac/SYNWAVE-FIRMWARE)** - Die Firmware der Controller in den Modulen: Endstufenpaletten, Netzteile und Hilfsüberwachung.
* **[SYNWAVE-OS](https://github.com/JuanenRac/SYNWAVE-OS)** - Das Linux-Abbild des Rechenmoduls mit Diensten, Aktualisierung und Wiederherstellung.
* **[SYNWAVE-INFRA](https://github.com/JuanenRac/SYNWAVE-INFRA)** - Auslieferung: Paketierung, Signierung, Komponentenlisten, Bereitstellung und Rücknahme.
* **[SYNWAVE-TOOLS](https://github.com/JuanenRac/SYNWAVE-TOOLS)** - Entwicklerwerkzeuge: Prüfer, Diagnose, Protokollanalyse und Laborhilfen.
* **[SYNWAVE-TEST](https://github.com/JuanenRac/SYNWAVE-TEST)** - Simulatoren, Konformitätsvektoren und Prüfstände für das gesamte Ökosystem.
* **[SYNWAVE-SDK](https://github.com/JuanenRac/SYNWAVE-SDK)** - Client-Bibliotheken für Programme, die die öffentliche API von SYNWAVE nutzen.
* **[SYNWAVE-UPDATER](https://github.com/JuanenRac/SYNWAVE-UPDATER)** - Findet, installiert und aktualisiert die SYNWAVE-Repositorys auf einem Rechner, Projekt für Projekt, per Kommandozeile oder in einem Fenster in acht Sprachen.

## 👤 Autor

**JuanenRac (Electro Hobby 3D)** · electrohobby3d@gmail.com

## 📄 Lizenz

Siehe [LICENSE](LICENSE) (GPL-3.0-or-later).
