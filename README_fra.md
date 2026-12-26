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
  <b>Français</b> |
  <a href="README_ita.md">Italiano</a> |
  <a href="README_jpn.md">日本語</a> |
  <a href="README_zho.md">简体中文</a> |
  <a href="README_por.md">Português</a>
</p>

**La frontière entre les services et le matériel : abstraction, pilotes et supervision.**

<p align="center">
  <img src="https://img.shields.io/badge/License-GPL%203.0--or--later-D90429.svg" alt="GPL-3.0-or-later">
  <img src="https://img.shields.io/badge/Language-C%2B%2B20-5E656E.svg" alt="Language: C++20">
  <img src="https://img.shields.io/badge/Version-0.0.7-D90429.svg" alt="Version: 0.0.7">
  <img src="https://img.shields.io/badge/Maturity-scaffolding-0B0B0D.svg" alt="Maturity: scaffolding">
</p>

---

**État réel:** Ce dépôt en est à ses débuts. Seul ce qui est indiqué ci-dessous est implémenté, et rien n'a fonctionné sur du matériel SYNWAVE réel.

---

## 📋 En un coup d'œil

| | |
|---|---|
| Version | `0.0.7` |
| Maturité | Phase initiale |
| Technologies | C++20 |
| Cible | Linux sur le module de calcul |
| Licence | GPL-3.0-or-later |
| Tests | 34 (`ctest`) |

## 📡 De quoi il s'agit

La frontière entre les services et le matériel : abstraction, pilotes et supervision.

SYNWAVE est un projet d'émetteur-excitateur numérique FM (87-108 MHz) et DAB (174-230 MHz) avec une sortie RF bas niveau pour amplificateurs externes. Ce sont des objectifs de conception, non des mesures.

## 🧩 Architecture

<p align="center">
  <img src="images/architecture.svg" alt="Architecture" width="100%">
</p>

Les services n'atteignent les périphériques que par lui. Chaque pilote a un équivalent simulé, car le matériel n'existe pas encore.

### Jumeau sur machine hôte et superviseur (simulation seulement)

- `control_config.hpp` contient chaque valeur réglée (latences, délais, essais, limites de température, ordres des étages, la graine) et la lit dans un fichier `clé = valeur` ; `tests/control_defaults.cfg` est le fichier de référence. Une clé inconnue, une valeur erronée ou des limites incohérentes sont refusées.
- `transmitter_twin.hpp` est un jumeau déterministe : trois étages de puissance (alimentation, exciteur, amplificateur de puissance) avec latence de commutation, la liaison FPGA qui coupe la RF, un signal de vie, un verrouillage et un capteur de température. Un banc injecte des défauts : perte du signal de vie, verrouillage ouvert, perte du capteur, lecture bloquée ou hors plage, panne de refroidissement et étages qui ne démarrent pas. Le jumeau compte tout étage commuté dans le désordre au lieu de le cacher.
- `supervisor.hpp` monte et descend les étages dans l'ordre configuré et garde la RF coupée dès que quelque chose dont elle dépend est incertain. Passer à l'antenne demande deux ordres, armer puis activer, et la disparition d'une condition ne rend jamais la RF. Une lecture indisponible n'est jamais lue comme un zéro.

Scénarios couverts par les tests sur machine hôte : démarrage, armement et activation, inhibition RF avec hystérésis, verrouillage (en marche et au démarrage), télémétrie perdue et brièvement interrompue, perte du capteur (courte et longue), capteur bloqué et hors plage, panne de refroidissement, essais de démarrage et leur limite, un étage plus lent que son délai, l'ordre de l'arrêt, démarrages refusés et répétabilité à partir d'une graine. Rien de tout cela n'a tourné sur du matériel.

## 🔧 Ce qui existe aujourd'hui

Une interface de périphérique et une liaison FPGA simulée qui démarre coupée, peut être coupée sur demande, se recoupe à la réinitialisation ou à la perte du signal de vie et indique si ce signal est actif. Un jumeau hôte de l'émetteur (trois étages de puissance avec latence, signal de vie, verrouillage, capteur de température et défauts injectables) avec un superviseur qui le démarre, le coupe et l'arrête dans un ordre configuré. Un fichier de configuration lu strictement (clés inconnues et limites incohérentes refusées) et des scénarios déterministes à graine fixe. Simulation seulement, avec des tests. Le superviseur ne rétablit jamais la RF de lui-même. Il accepte un ordre de coupure, aussi par une socket locale Linux qui n'existe que si elle est configurée et que sert un programme superviseur simulé, et il possède un asservissement lent de l'oscillateur de référence, désactivé par défaut, qui ne peut être activé tant que ses valeurs ne sont pas choisies. Dans la même simulation figurent des protections de l'amplificateur de puissance, de son alimentation et de la mesure RF, une coupure confirmée par trois lectures, la règle de la référence externe avec maintien, un contrôle de reprise désactivé par défaut et une vérification en lecture seule des registres de commande. Sans protections ni limites, le superviseur ne démarre aucun étage de puissance. Un superviseur simulé possède les états de l'émetteur, avec l'armement et l'activation comme deux ordres distincts ; lui aussi fonctionne seulement en simulation. Il comporte aussi un registre simulé des nœuds de l'unité, sans aucun chemin vers la RF.

Le superviseur simulé peut aussi proposer de reprendre après une coupure secteur (désactivé sauf activation), surveiller un appareil de réserve par le réseau et garder une boîte noire de la dernière minute avant un défaut verrouillé. Rien de cela n'arme ni ne donne la RF.

Sont aussi simulés, sur ordinateur seulement : le côté hôte du bus CAN, les règles I2C de la carte porteuse, les messages entre deux équipements et un programme de liaison avec lequel le superviseur fonctionne contre le FPGA simulé. Le superviseur coupe l'équipement quand le module convertisseur est trop chaud ou illisible. Un équipement qui n'a jamais eu de référence de temps peut être armé, avec une alarme ; une option désactivée d'origine le refuse.

## 📊 État du projet

| Élément | État |
|---|---|
| Structure, tests et CI | 🟡 |
| Fonctions | 🟡 |
| Validation sur matériel réel | 🔴 |

🟡 commencé, 💡 prévu, 🔴 non fait.

## 📂 Structure du dépôt

```text
SYNWAVE-CONTROL/
├── .github/
│       # Flux de travail et modèles
├── docs/
│       # Documentation et sources des figures
├── images/
│       # Bannière, icône et figures
├── include/
│       # En-têtes publics
├── tests/
│       # Tests
├── tools/
│       # Outils et validateur du dépôt
├── README.md, README_deu.md, README_fra.md, README_ita.md
│   README_jpn.md, README_por.md, README_spa.md, README_zho.md
│       # Ce document en huit langues
├── CODE_OF_CONDUCT.md, CONTRIBUTING.md, SECURITY.md
│   SUPPORT.md
│       # Contribution, conduite, sécurité et assistance
├── .gitattributes, .gitignore
│       # Réglages Git
├── CMakeLists.txt
│       # Configuration de compilation
├── build-test.bat, build-test.sh, build.bat, build.sh
│   test.bat, test.sh
│       # Lanceurs de compilation, test et exécution
├── CHANGELOG.md
│       # Historique des changements
├── LICENSE
│       # Texte de la licence
└── synwave.project.json
        # Manifeste du projet
```

<p align="center">
  <img src="images/repository-structure.svg" alt="Structure du dépôt" width="100%">
</p>

## 🚀 Prise en main

Vérifiez le dépôt, puis compilez et testez. Les compilations s'exécutent aussi sur GitHub Actions.

```bash
python tools/synwave_ci_validate.py
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build --config Debug
ctest --test-dir build -C Debug --output-on-failure
```

## 🛡️ Sécurité

Rien n'émet par défaut. L'armement est distinct de la configuration, l'inhibition RF matérielle indépendante a le dernier mot, et une valeur périmée ou absente est inconnue, jamais valide. Émettre exige une autorisation dans la plupart des pays.

## 🔗 Dépôts liés

**SYNWAVE** est composé de dépôts indépendants. Chacun a sa version, ses tests et son README ; voici toute la famille :

* **[SYNWAVE-CORE](https://github.com/JuanenRac/SYNWAVE-CORE)** - Le modèle commun de SYNWAVE : les contrats et définitions sur lesquels reposent les autres dépôts.
* **[SYNWAVE-DOCS](https://github.com/JuanenRac/SYNWAVE-DOCS)** - La documentation publique de SYNWAVE et les outils qui dessinent la marque et écrivent les README de tous les dépôts.
* **[SYNWAVE-SERVER](https://github.com/JuanenRac/SYNWAVE-SERVER)** - Le serveur de SYNWAVE : le point unique auquel les clients s'adressent pour l'API, l'état et l'orchestration.
* **[SYNWAVE-STUDIO](https://github.com/JuanenRac/SYNWAVE-STUDIO)** - L'application web pour configurer et exploiter SYNWAVE depuis un ordinateur.
* **[SYNWAVE-HMI](https://github.com/JuanenRac/SYNWAVE-HMI)** - La console locale de l'équipement, sur un écran tactile ESP32-P4.
* **[SYNWAVE-ANDROID](https://github.com/JuanenRac/SYNWAVE-ANDROID)** - L'application Android pour superviser et piloter SYNWAVE depuis un téléphone ou une tablette.
* **[SYNWAVE-IOS](https://github.com/JuanenRac/SYNWAVE-IOS)** - L'application iPhone pour superviser et piloter SYNWAVE, portage de l'application Android.
* **[SYNWAVE-WATCH-ANDROID](https://github.com/JuanenRac/SYNWAVE-WATCH-ANDROID)** - L'application Wear OS pour les alertes et un bref résumé de l'état au poignet.
* **[SYNWAVE-MEDIA](https://github.com/JuanenRac/SYNWAVE-MEDIA)** - Acquisition des médias : sources, tampons, rééchantillonnage et métadonnées avant l'encodage.
* **[SYNWAVE-ENCODER](https://github.com/JuanenRac/SYNWAVE-ENCODER)** - Les moteurs d'encodage de SYNWAVE, développés par le projet.
* **[SYNWAVE-MUX](https://github.com/JuanenRac/SYNWAVE-MUX)** - Multiplexage selon la norme de diffusion, pour la FM et le DAB.
* **[SYNWAVE-BROADCAST](https://github.com/JuanenRac/SYNWAVE-BROADCAST)** - Planification et coordination des services diffusés : profils, continuité et bascule.
* **SYNWAVE-CONTROL** (ce dépôt) - La frontière entre les services et le matériel : abstraction, pilotes et supervision.
* **[SYNWAVE-FPGA](https://github.com/JuanenRac/SYNWAVE-FPGA)** - La conception FPGA : la partie temps réel du trajet du signal et ses protections matérielles.
* **[SYNWAVE-RF](https://github.com/JuanenRac/SYNWAVE-RF)** - Contrôle RF : profils, autorisation d'émettre, données d'étalonnage et télémétrie.
* **[SYNWAVE-RF-ANALYZER](https://github.com/JuanenRac/SYNWAVE-RF-ANALYZER)** - Acquisition et mesure sur un échantillon couplé du signal de sortie.
* **[SYNWAVE-HARDWARE](https://github.com/JuanenRac/SYNWAVE-HARDWARE)** - Les fichiers de conception de la carte porteuse : convertisseurs, horloges, RF bas niveau et verrouillage.
* **[SYNWAVE-PA](https://github.com/JuanenRac/SYNWAVE-PA)** - La conception d'étages de puissance FM et DAB séparés, avec filtres et refroidissement.
* **[SYNWAVE-POWER](https://github.com/JuanenRac/SYNWAVE-POWER)** - La conception des alimentations, de la distribution continue, des protections et de l'ordre de mise sous tension.
* **[SYNWAVE-FIRMWARE](https://github.com/JuanenRac/SYNWAVE-FIRMWARE)** - Le micrologiciel des contrôleurs des modules : étages de puissance, alimentations et superviseur auxiliaire.
* **[SYNWAVE-OS](https://github.com/JuanenRac/SYNWAVE-OS)** - L'image Linux du module de calcul, avec ses services, ses mises à jour et sa récupération.
* **[SYNWAVE-INFRA](https://github.com/JuanenRac/SYNWAVE-INFRA)** - Livraison : empaquetage, signature, listes de composants, déploiement et retour arrière.
* **[SYNWAVE-TOOLS](https://github.com/JuanenRac/SYNWAVE-TOOLS)** - Outils de développement : validateurs, diagnostic, analyse de journaux et aides de laboratoire.
* **[SYNWAVE-TEST](https://github.com/JuanenRac/SYNWAVE-TEST)** - Simulateurs, vecteurs de conformité et bancs d'essai pour tout l'écosystème.
* **[SYNWAVE-SDK](https://github.com/JuanenRac/SYNWAVE-SDK)** - Bibliothèques clientes pour les programmes qui utilisent l'API publique de SYNWAVE.
* **[SYNWAVE-UPDATER](https://github.com/JuanenRac/SYNWAVE-UPDATER)** - Trouve, installe et met à jour les dépôts SYNWAVE sur un ordinateur, un projet à la fois, en ligne de commande ou dans une fenêtre en huit langues.

## 👤 Auteur

**JuanenRac (Electro Hobby 3D)** · electrohobby3d@gmail.com

## 📄 Licence

Voir [LICENSE](LICENSE) (GPL-3.0-or-later).
