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
  <a href="README_deu.md">Deutsch</a> |
  <a href="README_fra.md">Français</a> |
  <b>Italiano</b> |
  <a href="README_jpn.md">日本語</a> |
  <a href="README_zho.md">简体中文</a> |
  <a href="README_por.md">Português</a>
</p>

**Il confine tra i servizi e l'hardware: astrazione, driver e supervisione.**

<p align="center">
  <img src="https://img.shields.io/badge/License-GPL%203.0--or--later-D90429.svg" alt="GPL-3.0-or-later">
  <img src="https://img.shields.io/badge/Language-C%2B%2B20-5E656E.svg" alt="Language: C++20">
  <img src="https://img.shields.io/badge/Version-0.0.6-D90429.svg" alt="Version: 0.0.6">
  <img src="https://img.shields.io/badge/Maturity-scaffolding-0B0B0D.svg" alt="Maturity: scaffolding">
</p>

---

**Stato reale:** Questo repository è in una fase iniziale. È implementato solo quanto elencato sotto e nulla è stato eseguito su hardware SYNWAVE reale.

---

## 📋 In breve

| | |
|---|---|
| Versione | `0.0.6` |
| Maturità | Fase iniziale |
| Tecnologie | C++20 |
| Destinazione | Linux sul modulo di calcolo |
| Licenza | GPL-3.0-or-later |
| Test | 34 (`ctest`) |

## 📡 Che cos'è

Il confine tra i servizi e l'hardware: astrazione, driver e supervisione.

SYNWAVE è un progetto di trasmettitore ed eccitatore digitale FM (87-108 MHz) e DAB (174-230 MHz) con uscita RF a basso livello per amplificatori esterni. Sono obiettivi di progetto, non valori misurati.

## 🧩 Architettura

<p align="center">
  <img src="images/architecture.svg" alt="Architettura" width="100%">
</p>

I servizi raggiungono i dispositivi solo attraverso di esso. Ogni driver ha un equivalente simulato, perché l'hardware non esiste ancora.

### Gemello sull'host e supervisore (solo simulazione)

- `control_config.hpp` contiene ogni valore regolato (latenze, timeout, tentativi, limiti di temperatura, ordini degli stadi, il seme) e lo legge da un file `chiave = valore`; `tests/control_defaults.cfg` è il file di riferimento. Una chiave sconosciuta, un valore errato o limiti incoerenti vengono rifiutati.
- `transmitter_twin.hpp` è un gemello deterministico: tre stadi di potenza (alimentazione, eccitatore, amplificatore di potenza) con latenza di commutazione, il collegamento FPGA che silenzia la RF, un battito, un interblocco e un sensore di temperatura. Un banco inietta guasti: perdita del battito, interblocco aperto, caduta del sensore, lettura bloccata o fuori intervallo, guasto di raffreddamento e stadi che non partono. Il gemello conta ogni stadio commutato fuori ordine invece di nasconderlo.
- `supervisor.hpp` accende e spegne gli stadi nell'ordine configurato e tiene la RF silenziata ogni volta che qualcosa da cui dipende è in dubbio. Andare in onda richiede due comandi, armare e poi attivare, e il venir meno di una condizione non restituisce mai la RF. Una lettura non disponibile non viene mai letta come zero.

Scenari coperti dai test sull'host: avvio, armamento e attivazione, inibizione RF con isteresi, interblocco (in marcia e in avvio), telemetria persa e brevemente interrotta, caduta del sensore (breve e lunga), sensore bloccato e fuori intervallo, guasto di raffreddamento, tentativi di avvio e loro limite, uno stadio più lento del suo timeout, l'ordine di arresto, avvii rifiutati e ripetibilità a partire da un seme. Nulla di tutto ciò è stato eseguito su hardware.

## 🔧 Cosa c'è oggi

Un'interfaccia di dispositivo e un collegamento FPGA simulato che parte muto, può essere silenziato su richiesta, torna muto al reset o alla perdita del battito e indica se il battito è attivo. Un gemello host del trasmettitore (tre stadi di potenza con latenza, battito, interblocco, sensore di temperatura e guasti iniettabili) con un supervisore che lo avvia, lo silenzia e lo ferma in un ordine configurato. Un file di configurazione letto in modo rigoroso (chiavi sconosciute e limiti incoerenti vengono rifiutati) e scenari deterministici con seme fisso. Solo simulazione, con test. Il supervisore non riattiva mai la RF da solo. Accetta un comando di silenziamento, anche tramite un socket locale di Linux che esiste solo se configurato e servito da un programma supervisore simulato, e ha una disciplina lenta dell'oscillatore di riferimento, disattivata per impostazione predefinita, che non si può attivare finché non sono scelti i suoi valori. Nella stessa simulazione ci sono protezioni dell'amplificatore di potenza, della sua alimentazione e della misura RF, un silenziamento confermato da tre letture, la regola del riferimento esterno con mantenimento, un controllo di ripresa spento per impostazione predefinita e una verifica in sola lettura dei registri di controllo. Senza protezioni o limiti il supervisore non avvia alcuno stadio di potenza. Un supervisore simulato ha gli stati del trasmettitore, con armare e attivare come due comandi separati; anch'esso funziona solo in simulazione. Ha inoltre un registro simulato dei nodi dell'apparato, senza alcun percorso verso la RF.

Il supervisore simulato può anche proporre la ripresa dopo un'interruzione di rete elettrica (spento se non attivato), sorvegliare un apparato di riserva in rete e conservare una scatola nera dell'ultimo minuto prima di un guasto memorizzato. Nulla di questo arma o dà la RF.

Sono simulati anche, solo su computer: il lato host del bus CAN, le regole I2C della scheda portante, i messaggi tra due apparati e un programma di collegamento con cui il supervisore lavora con l'FPGA simulata. Il supervisore silenzia l'apparato quando il modulo convertitore è troppo caldo o non si può leggere. Un apparato che non ha mai avuto un riferimento di tempo si può armare, con un allarme; un'opzione spenta di fabbrica lo rifiuta.

## 📊 Stato del progetto

| Voce | Stato |
|---|---|
| Struttura, test e CI | 🟡 |
| Funzioni | 🟡 |
| Validazione su hardware reale | 🔴 |

🟡 avviato, 💡 previsto, 🔴 non fatto.

## 📂 Struttura del repository

```text
SYNWAVE-CONTROL/
├── .github/
│       # Flussi di lavoro e modelli
├── docs/
│       # Documentazione e sorgenti delle figure
├── images/
│       # Banner, icona e figure
├── include/
│       # Header pubblici
├── tests/
│       # Test
├── tools/
│       # Strumenti e validatore
├── README.md, README_deu.md, README_fra.md, README_ita.md
│   README_jpn.md, README_por.md, README_spa.md, README_zho.md
│       # Questo documento in otto lingue
├── CODE_OF_CONDUCT.md, CONTRIBUTING.md, SECURITY.md
│   SUPPORT.md
│       # Contributi, condotta, sicurezza e supporto
├── .gitattributes, .gitignore
│       # Impostazioni Git
├── CMakeLists.txt
│       # Configurazione di build
├── build-test.bat, build-test.sh, build.bat, build.sh
│   test.bat, test.sh
│       # Avviatori per compilare, provare ed eseguire
├── CHANGELOG.md
│       # Cronologia delle modifiche
├── LICENSE
│       # Testo della licenza
└── synwave.project.json
        # Manifesto del progetto
```

<p align="center">
  <img src="images/repository-structure.svg" alt="Struttura del repository" width="100%">
</p>

## 🚀 Primi passi

Controllate il repository, poi compilate e provate. Le compilazioni vengono eseguite anche su GitHub Actions.

```bash
python tools/synwave_ci_validate.py
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build --config Debug
ctest --test-dir build -C Debug --output-on-failure
```

## 🛡️ Sicurezza

Nulla trasmette per impostazione predefinita. Armare è distinto dal configurare, l'inibizione RF hardware indipendente ha l'ultima parola e un dato scaduto o mancante è sconosciuto, mai valido. Trasmettere richiede una licenza nella maggior parte dei paesi.

## 🔗 Repository collegati

**SYNWAVE** è formato da repository indipendenti. Ognuno ha la sua versione, i suoi test e il suo README; questa è l'intera famiglia:

* **[SYNWAVE-CORE](https://github.com/JuanenRac/SYNWAVE-CORE)** - Il modello comune di SYNWAVE: i contratti e le definizioni su cui si basano gli altri repository.
* **[SYNWAVE-DOCS](https://github.com/JuanenRac/SYNWAVE-DOCS)** - La documentazione pubblica di SYNWAVE e gli strumenti che disegnano il marchio e scrivono i README di tutti i repository.
* **[SYNWAVE-SERVER](https://github.com/JuanenRac/SYNWAVE-SERVER)** - Il server di SYNWAVE: il punto unico con cui parlano i client per API, stato e orchestrazione.
* **[SYNWAVE-STUDIO](https://github.com/JuanenRac/SYNWAVE-STUDIO)** - L'applicazione web per configurare e usare SYNWAVE da un computer.
* **[SYNWAVE-HMI](https://github.com/JuanenRac/SYNWAVE-HMI)** - La console locale dell'apparato, su un display touch ESP32-P4.
* **[SYNWAVE-ANDROID](https://github.com/JuanenRac/SYNWAVE-ANDROID)** - L'app Android per supervisionare e controllare SYNWAVE da telefono o tablet.
* **[SYNWAVE-IOS](https://github.com/JuanenRac/SYNWAVE-IOS)** - L'app per iPhone per supervisionare e controllare SYNWAVE, adattamento di quella Android.
* **[SYNWAVE-WATCH-ANDROID](https://github.com/JuanenRac/SYNWAVE-WATCH-ANDROID)** - L'app Wear OS per avvisi e un breve riepilogo dello stato al polso.
* **[SYNWAVE-MEDIA](https://github.com/JuanenRac/SYNWAVE-MEDIA)** - Acquisizione dei contenuti: sorgenti, buffer, ricampionamento e metadati prima della codifica.
* **[SYNWAVE-ENCODER](https://github.com/JuanenRac/SYNWAVE-ENCODER)** - I motori di codifica di SYNWAVE, sviluppati dal progetto.
* **[SYNWAVE-MUX](https://github.com/JuanenRac/SYNWAVE-MUX)** - Multiplazione secondo lo standard di diffusione, per FM e DAB.
* **[SYNWAVE-BROADCAST](https://github.com/JuanenRac/SYNWAVE-BROADCAST)** - Pianificazione e coordinamento dei servizi in onda: profili, continuità e failover.
* **SYNWAVE-CONTROL** (questo repository) - Il confine tra i servizi e l'hardware: astrazione, driver e supervisione.
* **[SYNWAVE-FPGA](https://github.com/JuanenRac/SYNWAVE-FPGA)** - Il progetto FPGA: la parte in tempo reale del percorso del segnale e le sue protezioni hardware.
* **[SYNWAVE-RF](https://github.com/JuanenRac/SYNWAVE-RF)** - Controllo RF: profili, permesso di trasmissione, dati di calibrazione e telemetria.
* **[SYNWAVE-RF-ANALYZER](https://github.com/JuanenRac/SYNWAVE-RF-ANALYZER)** - Acquisizione e misura su un campione accoppiato del segnale in uscita.
* **[SYNWAVE-HARDWARE](https://github.com/JuanenRac/SYNWAVE-HARDWARE)** - I file di progetto della scheda carrier: convertitori, clock, RF a basso livello e interblocco.
* **[SYNWAVE-PA](https://github.com/JuanenRac/SYNWAVE-PA)** - Il progetto di stadi di potenza FM e DAB separati, con filtri e raffreddamento.
* **[SYNWAVE-POWER](https://github.com/JuanenRac/SYNWAVE-POWER)** - Il progetto di alimentatori, distribuzione in continua, protezioni e sequenza di accensione.
* **[SYNWAVE-FIRMWARE](https://github.com/JuanenRac/SYNWAVE-FIRMWARE)** - Il firmware dei controllori nei moduli: stadi di potenza, alimentatori e supervisore ausiliario.
* **[SYNWAVE-OS](https://github.com/JuanenRac/SYNWAVE-OS)** - L'immagine Linux del modulo di calcolo, con servizi, aggiornamenti e ripristino.
* **[SYNWAVE-INFRA](https://github.com/JuanenRac/SYNWAVE-INFRA)** - Distribuzione: pacchetti, firma, elenchi dei componenti, installazione e ripristino.
* **[SYNWAVE-TOOLS](https://github.com/JuanenRac/SYNWAVE-TOOLS)** - Strumenti di sviluppo: validatori, diagnostica, analisi dei log e ausili da laboratorio.
* **[SYNWAVE-TEST](https://github.com/JuanenRac/SYNWAVE-TEST)** - Simulatori, vettori di conformità e banchi di prova per tutto l'ecosistema.
* **[SYNWAVE-SDK](https://github.com/JuanenRac/SYNWAVE-SDK)** - Librerie client per i programmi che usano l'API pubblica di SYNWAVE.
* **[SYNWAVE-UPDATER](https://github.com/JuanenRac/SYNWAVE-UPDATER)** - Trova, installa e aggiorna i repository SYNWAVE su un computer, un progetto alla volta, da riga di comando o da una finestra in otto lingue.

## 👤 Autore

**JuanenRac (Electro Hobby 3D)** · electrohobby3d@gmail.com

## 📄 Licenza

Vedi [LICENSE](LICENSE) (GPL-3.0-or-later).
