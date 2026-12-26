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
  <b>Español</b> |
  <a href="README_deu.md">Deutsch</a> |
  <a href="README_fra.md">Français</a> |
  <a href="README_ita.md">Italiano</a> |
  <a href="README_jpn.md">日本語</a> |
  <a href="README_zho.md">简体中文</a> |
  <a href="README_por.md">Português</a>
</p>

**La frontera entre los servicios y el hardware: abstracción, controladores y supervisión.**

<p align="center">
  <img src="https://img.shields.io/badge/License-GPL%203.0--or--later-D90429.svg" alt="GPL-3.0-or-later">
  <img src="https://img.shields.io/badge/Language-C%2B%2B20-5E656E.svg" alt="Language: C++20">
  <img src="https://img.shields.io/badge/Version-0.0.6-D90429.svg" alt="Version: 0.0.6">
  <img src="https://img.shields.io/badge/Maturity-scaffolding-0B0B0D.svg" alt="Maturity: scaffolding">
</p>

---

**Estado real:** Este repositorio está en una fase inicial. Solo está implementado lo que se indica abajo y nada se ha probado en hardware real de SYNWAVE.

---

## 📋 De un vistazo

| | |
|---|---|
| Versión | `0.0.6` |
| Madurez | Fase inicial |
| Tecnología | C++20 |
| Destino | Linux en el módulo de cómputo |
| Licencia | GPL-3.0-or-later |
| Pruebas | 34 (`ctest`) |

## 📡 Qué es

La frontera entre los servicios y el hardware: abstracción, controladores y supervisión.

SYNWAVE es un proyecto de transmisor y excitador digital FM (87-108 MHz) y DAB (174-230 MHz) con salida RF de bajo nivel para amplificadores externos. Son objetivos de diseño, no cifras medidas.

## 🧩 Arquitectura

<p align="center">
  <img src="images/architecture.svg" alt="Arquitectura" width="100%">
</p>

Los servicios llegan a los dispositivos solo a través de este repositorio. Cada controlador tiene un sustituto simulado, porque el hardware todavía no existe.

### Gemelo en el equipo anfitrión y supervisor (solo simulación)

- `control_config.hpp` guarda cada valor ajustable (latencias, tiempos de espera, reintentos, límites de temperatura, orden de las etapas, la semilla) y lo lee de un fichero `clave = valor`; `tests/control_defaults.cfg` es el fichero de referencia. Una clave desconocida, un valor erróneo o unos límites incoherentes se rechazan.
- `transmitter_twin.hpp` es un gemelo determinista: tres etapas de potencia (alimentación, excitador, amplificador de potencia) con latencia de conmutación, el enlace FPGA que silencia la RF, un latido, un enclavamiento y un sensor de temperatura. Un banco inyecta fallos: pérdida del latido, enclavamiento abierto, caída del sensor, lectura bloqueada o fuera de rango, fallo de refrigeración y etapas que no arrancan. El gemelo cuenta cualquier etapa conmutada fuera de orden en vez de ocultarla.
- `supervisor.hpp` arranca y para las etapas en el orden configurado y mantiene la RF silenciada siempre que algo de lo que depende esté en duda. Salir al aire exige dos órdenes, armar y después activar, y que una condición desaparezca nunca devuelve la RF. Una lectura no disponible nunca se toma como un cero.

Escenarios cubiertos por las pruebas en el equipo anfitrión: arranque, armado y activación, inhibición de RF con histéresis, enclavamiento (en marcha y durante el arranque), telemetría perdida y brevemente interrumpida, caída del sensor (corta y larga), sensor bloqueado y fuera de rango, fallo de refrigeración, reintentos de arranque y su límite, una etapa más lenta que su tiempo de espera, el orden de la parada, arranques rechazados y repetibilidad a partir de una semilla. Nada de esto se ha ejecutado en hardware.

## 🔧 Qué hay hoy

Una interfaz de dispositivo y un enlace FPGA simulado que arranca silenciado, puede silenciarse a petición, vuelve a silenciarse al reiniciar o perder el latido e informa de si su latido está vivo. Un gemelo en el anfitrión del transmisor (tres etapas de potencia con latencia, latido, enclavamiento, sensor de temperatura y fallos inyectables) con un supervisor que lo arranca, lo silencia y lo detiene en un orden configurado. Un fichero de configuración de lectura estricta (rechaza claves desconocidas y límites incoherentes) y escenarios deterministas con semilla fija. Solo simulación, con pruebas. El supervisor nunca reactiva la RF por sí solo. Admite una orden de silencio, también por un socket local de Linux que solo existe si se configura y que atiende un programa supervisor simulado, y tiene un disciplinado lento del oscilador de referencia, apagado por defecto, que no puede activarse hasta elegir sus valores. En la misma simulación tiene protecciones del amplificador de potencia, de su alimentación y de la medida de RF, un silencio confirmado por tres lecturas, la regla de la referencia externa y su mantenimiento, una comprobación de reanudación apagada por defecto y una comprobación de solo lectura de los registros de control. Un supervisor sin protecciones o sin límites no arranca ninguna etapa de potencia. Un supervisor simulado tiene los estados del transmisor, con armar y activar como dos órdenes separadas; también funciona solo en simulación. Tiene además un registro simulado de los nodos del equipo, sin ningún camino hacia la RF.

El supervisor simulado puede además ofrecer reanudar tras un corte de red (apagado salvo que se active), vigilar un equipo de reserva por la red y guardar una caja negra del último minuto antes de un fallo enclavado. Nada de esto arma ni da RF.

También se simulan, solo en un ordenador: el extremo anfitrión del bus CAN, las reglas I2C de la placa portadora, los mensajes entre dos equipos y un programa de enlace con el que el supervisor funciona contra la FPGA simulada. El supervisor silencia el equipo cuando el módulo conversor está demasiado caliente o no se puede leer. Un equipo que nunca tuvo referencia de tiempo se puede armar, con una alarma; una opción apagada de fábrica lo impide.

## 📊 Estado del proyecto

| Elemento | Estado |
|---|---|
| Estructura, pruebas y CI | 🟡 |
| Funciones | 🟡 |
| Validación en hardware real | 🔴 |

🟡 empezado, 💡 previsto, 🔴 sin hacer.

## 📂 Estructura del repositorio

```text
SYNWAVE-CONTROL/
├── .github/
│       # Flujos de trabajo y plantillas
├── docs/
│       # Documentación y fuentes de las figuras
├── images/
│       # Banner, icono y figuras
├── include/
│       # Cabeceras públicas
├── tests/
│       # Pruebas
├── tools/
│       # Herramientas y validador del repositorio
├── README.md, README_deu.md, README_fra.md, README_ita.md
│   README_jpn.md, README_por.md, README_spa.md, README_zho.md
│       # Este documento en ocho idiomas
├── CODE_OF_CONDUCT.md, CONTRIBUTING.md, SECURITY.md
│   SUPPORT.md
│       # Contribución, conducta, seguridad y soporte
├── .gitattributes, .gitignore
│       # Ajustes de Git
├── CMakeLists.txt
│       # Configuración de compilación
├── build-test.bat, build-test.sh, build.bat, build.sh
│   test.bat, test.sh
│       # Lanzadores para compilar, probar y ejecutar
├── CHANGELOG.md
│       # Historial de cambios
├── LICENSE
│       # Texto de la licencia
└── synwave.project.json
        # Manifiesto del proyecto
```

<p align="center">
  <img src="images/repository-structure.svg" alt="Estructura del repositorio" width="100%">
</p>

## 🚀 Primeros pasos

Comprueba el repositorio y después compílalo y pruébalo. Las compilaciones se ejecutan además en GitHub Actions.

```bash
python tools/synwave_ci_validate.py
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build --config Debug
ctest --test-dir build -C Debug --output-on-failure
```

## 🛡️ Seguridad

Nada transmite por defecto. Armar es distinto de configurar, la inhibición de RF por hardware, independiente, tiene la última palabra y un dato caducado o ausente es desconocido, nunca correcto. Transmitir requiere licencia en la mayoría de países.

## 🔗 Repositorios relacionados

**SYNWAVE** está formado por repositorios independientes. Cada uno tiene su versión, sus pruebas y su README; esta es la familia completa:

* **[SYNWAVE-CORE](https://github.com/JuanenRac/SYNWAVE-CORE)** - El modelo común de SYNWAVE: los contratos y definiciones sobre los que se construyen los demás repositorios.
* **[SYNWAVE-DOCS](https://github.com/JuanenRac/SYNWAVE-DOCS)** - La documentación pública de SYNWAVE y las herramientas que dibujan la marca y escriben los README de todos los repositorios.
* **[SYNWAVE-SERVER](https://github.com/JuanenRac/SYNWAVE-SERVER)** - El servidor de SYNWAVE: el punto único con el que hablan los clientes para la API, el estado y la orquestación.
* **[SYNWAVE-STUDIO](https://github.com/JuanenRac/SYNWAVE-STUDIO)** - La aplicación web para configurar y operar SYNWAVE desde un ordenador.
* **[SYNWAVE-HMI](https://github.com/JuanenRac/SYNWAVE-HMI)** - La consola local del equipo, en una pantalla táctil ESP32-P4.
* **[SYNWAVE-ANDROID](https://github.com/JuanenRac/SYNWAVE-ANDROID)** - La aplicación Android para supervisar y controlar SYNWAVE desde un móvil o una tableta.
* **[SYNWAVE-IOS](https://github.com/JuanenRac/SYNWAVE-IOS)** - La aplicación para iPhone para supervisar y controlar SYNWAVE, adaptación de la de Android.
* **[SYNWAVE-WATCH-ANDROID](https://github.com/JuanenRac/SYNWAVE-WATCH-ANDROID)** - La aplicación Wear OS para alertas y un resumen breve del estado en la muñeca.
* **[SYNWAVE-MEDIA](https://github.com/JuanenRac/SYNWAVE-MEDIA)** - Ingesta de medios: fuentes, búferes, remuestreo y metadatos antes de codificar.
* **[SYNWAVE-ENCODER](https://github.com/JuanenRac/SYNWAVE-ENCODER)** - Los motores de codificación de SYNWAVE, desarrollados por el proyecto.
* **[SYNWAVE-MUX](https://github.com/JuanenRac/SYNWAVE-MUX)** - Multiplexación según cada estándar de difusión, para FM y DAB.
* **[SYNWAVE-BROADCAST](https://github.com/JuanenRac/SYNWAVE-BROADCAST)** - Planificación y coordinación de los servicios en emisión: perfiles, continuidad y conmutación por fallo.
* **SYNWAVE-CONTROL** (este repositorio) - La frontera entre los servicios y el hardware: abstracción, controladores y supervisión.
* **[SYNWAVE-FPGA](https://github.com/JuanenRac/SYNWAVE-FPGA)** - El diseño de la FPGA: la parte de tiempo real del camino de la señal y sus protecciones en hardware.
* **[SYNWAVE-RF](https://github.com/JuanenRac/SYNWAVE-RF)** - Control de RF: perfiles, permiso para transmitir, datos de calibración y telemetría.
* **[SYNWAVE-RF-ANALYZER](https://github.com/JuanenRac/SYNWAVE-RF-ANALYZER)** - Adquisición y medida sobre una muestra acoplada de la señal de salida.
* **[SYNWAVE-HARDWARE](https://github.com/JuanenRac/SYNWAVE-HARDWARE)** - Los ficheros de diseño de la placa portadora: conversores, relojes, RF de bajo nivel y enclavamiento.
* **[SYNWAVE-PA](https://github.com/JuanenRac/SYNWAVE-PA)** - El diseño de las etapas de potencia FM y DAB por separado, con sus filtros y refrigeración.
* **[SYNWAVE-POWER](https://github.com/JuanenRac/SYNWAVE-POWER)** - El diseño de las fuentes, la distribución en continua, las protecciones y el orden de encendido.
* **[SYNWAVE-FIRMWARE](https://github.com/JuanenRac/SYNWAVE-FIRMWARE)** - El firmware de los controladores de los módulos: etapas de potencia, fuentes y supervisor auxiliar.
* **[SYNWAVE-OS](https://github.com/JuanenRac/SYNWAVE-OS)** - La imagen Linux del módulo de cómputo, con sus servicios, actualización y recuperación.
* **[SYNWAVE-INFRA](https://github.com/JuanenRac/SYNWAVE-INFRA)** - Entrega: empaquetado, firma, listas de componentes, despliegue y vuelta atrás.
* **[SYNWAVE-TOOLS](https://github.com/JuanenRac/SYNWAVE-TOOLS)** - Herramientas de desarrollo: validadores, diagnóstico, análisis de registros y ayudas de laboratorio.
* **[SYNWAVE-TEST](https://github.com/JuanenRac/SYNWAVE-TEST)** - Simuladores, vectores de conformidad y bancos de prueba para todo el ecosistema.
* **[SYNWAVE-SDK](https://github.com/JuanenRac/SYNWAVE-SDK)** - Librerías cliente para programas que usan la API pública de SYNWAVE.
* **[SYNWAVE-UPDATER](https://github.com/JuanenRac/SYNWAVE-UPDATER)** - Busca, instala y actualiza los repositorios de SYNWAVE en un ordenador, un proyecto cada vez, desde la línea de comandos o una ventana en ocho idiomas.

## 👤 Autor

**JuanenRac (Electro Hobby 3D)** · electrohobby3d@gmail.com

## 📄 Licencia

Consulte [LICENSE](LICENSE) (GPL-3.0-or-later).
