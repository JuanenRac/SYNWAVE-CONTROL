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
  <a href="README_ita.md">Italiano</a> |
  <a href="README_jpn.md">日本語</a> |
  <a href="README_zho.md">简体中文</a> |
  <b>Português</b>
</p>

**A fronteira entre os serviços e o hardware: abstração, controladores e supervisão.**

<p align="center">
  <img src="https://img.shields.io/badge/License-GPL%203.0--or--later-D90429.svg" alt="GPL-3.0-or-later">
  <img src="https://img.shields.io/badge/Language-C%2B%2B20-5E656E.svg" alt="Language: C++20">
  <img src="https://img.shields.io/badge/Version-0.0.6-D90429.svg" alt="Version: 0.0.6">
  <img src="https://img.shields.io/badge/Maturity-scaffolding-0B0B0D.svg" alt="Maturity: scaffolding">
</p>

---

**Estado real:** Este repositório está numa fase inicial. Só está implementado o indicado abaixo e nada foi executado em hardware real SYNWAVE.

---

## 📋 Resumo

| | |
|---|---|
| Versão | `0.0.6` |
| Maturidade | Fase inicial |
| Tecnologia | C++20 |
| Destino | Linux no módulo de computação |
| Licença | GPL-3.0-or-later |
| Testes | 34 (`ctest`) |

## 📡 O que é

A fronteira entre os serviços e o hardware: abstração, controladores e supervisão.

O SYNWAVE é um projeto de emissor e excitador digital FM (87-108 MHz) e DAB (174-230 MHz) com saída RF de baixo nível para amplificadores externos. São objetivos de desenho, não valores medidos.

## 🧩 Arquitetura

<p align="center">
  <img src="images/architecture.svg" alt="Arquitetura" width="100%">
</p>

Os serviços só chegam aos dispositivos através dele. Cada controlador tem um substituto simulado, porque o hardware ainda não existe.

### Gémeo no computador anfitrião e supervisor (apenas simulação)

- `control_config.hpp` guarda todos os valores ajustados (latências, tempos limite, repetições, limites de temperatura, ordens das etapas, a semente) e lê-os de um ficheiro `chave = valor`; `tests/control_defaults.cfg` é o ficheiro de referência. Uma chave desconhecida, um valor errado ou limites incoerentes são recusados.
- `transmitter_twin.hpp` é um gémeo determinista: três etapas de potência (alimentação, excitador, amplificador de potência) com latência de comutação, a ligação FPGA que silencia a RF, um sinal de vida, um intertravamento e um sensor de temperatura. Uma bancada injeta falhas: perda do sinal de vida, intertravamento aberto, queda do sensor, leitura bloqueada ou fora de gama, falha de arrefecimento e etapas que não arrancam. O gémeo conta qualquer etapa comutada fora de ordem em vez de a esconder.
- `supervisor.hpp` arranca e pára as etapas pela ordem configurada e mantém a RF silenciada sempre que algo de que depende esteja em dúvida. Ir para o ar exige duas ordens, armar e depois ativar, e o desaparecimento de uma condição nunca devolve a RF. Uma leitura indisponível nunca é lida como zero.

Cenários cobertos pelos testes no computador anfitrião: arranque, armar e ativar, inibição de RF com histerese, intertravamento (em marcha e a arrancar), telemetria perdida e brevemente interrompida, queda do sensor (curta e longa), sensor bloqueado e fora de gama, falha de arrefecimento, repetições de arranque e o seu limite, uma etapa mais lenta que o seu tempo limite, a ordem da paragem, arranques recusados e repetibilidade a partir de uma semente. Nada disto correu em hardware.

## 🔧 O que existe hoje

Uma interface de dispositivo e uma ligação FPGA simulada que arranca silenciada, pode ser silenciada a pedido, volta a silenciar ao reiniciar ou perder o sinal de vida e indica se esse sinal está ativo. Um gémeo no anfitrião do emissor (três andares de potência com latência, sinal de vida, interbloqueio, sensor de temperatura e falhas injetáveis) com um supervisor que o arranca, silencia e para por uma ordem configurada. Um ficheiro de configuração lido de forma estrita (chaves desconhecidas e limites incoerentes são recusados) e cenários deterministas com semente fixa. Apenas simulação, com testes. O supervisor nunca reativa a RF por si. Aceita uma ordem de silêncio, também por um socket local de Linux que só existe quando configurado e servido por um programa supervisor simulado, e tem uma disciplina lenta do oscilador de referência, desligada por omissão, que não pode ser ativada enquanto os seus valores não forem escolhidos. Na mesma simulação há proteções do amplificador de potência, da sua alimentação e da medição de RF, um silêncio confirmado por três leituras, a regra da referência externa com manutenção, uma verificação de retoma desligada por omissão e uma verificação só de leitura dos registos de controlo. Um supervisor sem proteções ou limites não arranca nenhum andar de potência. Um supervisor simulado tem os estados do emissor, com armar e ativar como duas ordens separadas; também só funciona em simulação. Tem ainda um registo simulado dos nós da unidade, sem qualquer caminho para a RF.

O supervisor simulado pode ainda propor a retoma após um corte de energia (desligado se não for ativado), vigiar um equipamento de reserva pela rede e guardar uma caixa negra do último minuto antes de uma falha retida. Nada disto arma nem dá RF.

São também simulados, apenas num computador: o lado anfitrião do barramento CAN, as regras I2C da placa portadora, as mensagens entre dois equipamentos e um programa de ligação com o qual o supervisor funciona contra a FPGA simulada. O supervisor silencia o equipamento quando o módulo conversor está demasiado quente ou não pode ser lido. Um equipamento que nunca teve referência de tempo pode ser armado, com um alarme; uma opção desligada de origem recusa-o.

## 📊 Estado do projeto

| Item | Estado |
|---|---|
| Estrutura, testes e CI | 🟡 |
| Funcionalidades | 🟡 |
| Validação em hardware real | 🔴 |

🟡 iniciado, 💡 previsto, 🔴 por fazer.

## 📂 Estrutura do repositório

```text
SYNWAVE-CONTROL/
├── .github/
│       # Fluxos de trabalho e modelos
├── docs/
│       # Documentação e fontes das figuras
├── images/
│       # Banner, ícone e figuras
├── include/
│       # Cabeçalhos públicos
├── tests/
│       # Testes
├── tools/
│       # Ferramentas e validador
├── README.md, README_deu.md, README_fra.md, README_ita.md
│   README_jpn.md, README_por.md, README_spa.md, README_zho.md
│       # Este documento em oito idiomas
├── CODE_OF_CONDUCT.md, CONTRIBUTING.md, SECURITY.md
│   SUPPORT.md
│       # Contribuição, conduta, segurança e apoio
├── .gitattributes, .gitignore
│       # Definições do Git
├── CMakeLists.txt
│       # Configuração de compilação
├── build-test.bat, build-test.sh, build.bat, build.sh
│   test.bat, test.sh
│       # Lançadores para compilar, testar e executar
├── CHANGELOG.md
│       # Histórico de alterações
├── LICENSE
│       # Texto da licença
└── synwave.project.json
        # Manifesto do projeto
```

<p align="center">
  <img src="images/repository-structure.svg" alt="Estrutura do repositório" width="100%">
</p>

## 🚀 Primeiros passos

Verifique o repositório e depois compile e teste. As compilações também correm no GitHub Actions.

```bash
python tools/synwave_ci_validate.py
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build --config Debug
ctest --test-dir build -C Debug --output-on-failure
```

## 🛡️ Segurança

Nada emite por omissão. Armar é distinto de configurar, a inibição de RF por hardware, independente, tem a última palavra, e um valor desatualizado ou em falta é desconhecido, nunca bom. Emitir exige licença na maioria dos países.

## 🔗 Repositórios relacionados

**SYNWAVE** é composto por repositórios independentes. Cada um tem a sua versão, os seus testes e o seu README; esta é a família completa:

* **[SYNWAVE-CORE](https://github.com/JuanenRac/SYNWAVE-CORE)** - O modelo comum do SYNWAVE: os contratos e definições em que os outros repositórios assentam.
* **[SYNWAVE-DOCS](https://github.com/JuanenRac/SYNWAVE-DOCS)** - A documentação pública do SYNWAVE e as ferramentas que desenham a marca e escrevem os README de todos os repositórios.
* **[SYNWAVE-SERVER](https://github.com/JuanenRac/SYNWAVE-SERVER)** - O servidor do SYNWAVE: o ponto único com que os clientes falam para a API, o estado e a orquestração.
* **[SYNWAVE-STUDIO](https://github.com/JuanenRac/SYNWAVE-STUDIO)** - A aplicação web para configurar e operar o SYNWAVE a partir de um computador.
* **[SYNWAVE-HMI](https://github.com/JuanenRac/SYNWAVE-HMI)** - A consola local do equipamento, num ecrã tátil ESP32-P4.
* **[SYNWAVE-ANDROID](https://github.com/JuanenRac/SYNWAVE-ANDROID)** - A aplicação Android para supervisionar e controlar o SYNWAVE a partir de um telemóvel ou tablet.
* **[SYNWAVE-IOS](https://github.com/JuanenRac/SYNWAVE-IOS)** - A aplicação para iPhone para supervisionar e controlar o SYNWAVE, uma adaptação da versão Android.
* **[SYNWAVE-WATCH-ANDROID](https://github.com/JuanenRac/SYNWAVE-WATCH-ANDROID)** - A aplicação Wear OS para alertas e um resumo breve do estado no pulso.
* **[SYNWAVE-MEDIA](https://github.com/JuanenRac/SYNWAVE-MEDIA)** - Ingestão de média: fontes, buffers, reamostragem e metadados antes da codificação.
* **[SYNWAVE-ENCODER](https://github.com/JuanenRac/SYNWAVE-ENCODER)** - Os motores de codificação do SYNWAVE, desenvolvidos pelo projeto.
* **[SYNWAVE-MUX](https://github.com/JuanenRac/SYNWAVE-MUX)** - Multiplexagem conforme a norma de difusão, para FM e DAB.
* **[SYNWAVE-BROADCAST](https://github.com/JuanenRac/SYNWAVE-BROADCAST)** - Planeamento e coordenação dos serviços no ar: perfis, continuidade e comutação em falha.
* **SYNWAVE-CONTROL** (este repositório) - A fronteira entre os serviços e o hardware: abstração, controladores e supervisão.
* **[SYNWAVE-FPGA](https://github.com/JuanenRac/SYNWAVE-FPGA)** - O desenho da FPGA: a parte de tempo real do caminho do sinal e as suas proteções em hardware.
* **[SYNWAVE-RF](https://github.com/JuanenRac/SYNWAVE-RF)** - Controlo de RF: perfis, permissão para emitir, dados de calibração e telemetria.
* **[SYNWAVE-RF-ANALYZER](https://github.com/JuanenRac/SYNWAVE-RF-ANALYZER)** - Aquisição e medição sobre uma amostra acoplada do sinal de saída.
* **[SYNWAVE-HARDWARE](https://github.com/JuanenRac/SYNWAVE-HARDWARE)** - Os ficheiros de desenho da placa de suporte: conversores, relógios, RF de baixo nível e encravamento.
* **[SYNWAVE-PA](https://github.com/JuanenRac/SYNWAVE-PA)** - O desenho de andares de potência FM e DAB separados, com filtros e arrefecimento.
* **[SYNWAVE-POWER](https://github.com/JuanenRac/SYNWAVE-POWER)** - O desenho das fontes, da distribuição em corrente contínua, das proteções e da ordem de arranque.
* **[SYNWAVE-FIRMWARE](https://github.com/JuanenRac/SYNWAVE-FIRMWARE)** - O firmware dos controladores dos módulos: andares de potência, fontes e supervisor auxiliar.
* **[SYNWAVE-OS](https://github.com/JuanenRac/SYNWAVE-OS)** - A imagem Linux do módulo de computação, com serviços, atualização e recuperação.
* **[SYNWAVE-INFRA](https://github.com/JuanenRac/SYNWAVE-INFRA)** - Entrega: empacotamento, assinatura, listas de componentes, instalação e reversão.
* **[SYNWAVE-TOOLS](https://github.com/JuanenRac/SYNWAVE-TOOLS)** - Ferramentas de desenvolvimento: validadores, diagnóstico, análise de registos e apoios de laboratório.
* **[SYNWAVE-TEST](https://github.com/JuanenRac/SYNWAVE-TEST)** - Simuladores, vetores de conformidade e bancadas de ensaio para todo o ecossistema.
* **[SYNWAVE-SDK](https://github.com/JuanenRac/SYNWAVE-SDK)** - Bibliotecas cliente para programas que usam a API pública do SYNWAVE.
* **[SYNWAVE-UPDATER](https://github.com/JuanenRac/SYNWAVE-UPDATER)** - Encontra, instala e atualiza os repositórios SYNWAVE num computador, um projeto de cada vez, na linha de comandos ou numa janela em oito idiomas.

## 👤 Autor

**JuanenRac (Electro Hobby 3D)** · electrohobby3d@gmail.com

## 📄 Licença

Consulte [LICENSE](LICENSE) (GPL-3.0-or-later).
