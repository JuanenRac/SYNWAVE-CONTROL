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
  <b>简体中文</b> |
  <a href="README_por.md">Português</a>
</p>

**服务与硬件之间的边界：抽象层、驱动和监督。**

<p align="center">
  <img src="https://img.shields.io/badge/License-GPL%203.0--or--later-D90429.svg" alt="GPL-3.0-or-later">
  <img src="https://img.shields.io/badge/Language-C%2B%2B20-5E656E.svg" alt="Language: C++20">
  <img src="https://img.shields.io/badge/Version-0.0.6-D90429.svg" alt="Version: 0.0.6">
  <img src="https://img.shields.io/badge/Maturity-scaffolding-0B0B0D.svg" alt="Maturity: scaffolding">
</p>

---

**真实状态:** 本仓库处于初期阶段。仅实现了下列内容，也未在任何 SYNWAVE 实体硬件上运行过。

---

## 📋 概览

| | |
|---|---|
| 版本 | `0.0.6` |
| 成熟度 | 初期阶段 |
| 技术栈 | C++20 |
| 目标环境 | 计算模块上的 Linux |
| 许可证 | GPL-3.0-or-later |
| 测试 | 34 (`ctest`) |

## 📡 项目简介

服务与硬件之间的边界：抽象层、驱动和监督。

SYNWAVE 是一个数字 FM（87-108 MHz）与 DAB（174-230 MHz）发射机/激励器项目，提供用于外部功放的低电平射频输出。以上为设计目标，并非实测数据。

## 🧩 架构

<p align="center">
  <img src="images/architecture.svg" alt="架构" width="100%">
</p>

服务只能通过它访问设备。由于硬件尚不存在，每个驱动都有模拟后端。

### 主机孪生与监督器（仅模拟）

- `control_config.hpp` 保存所有调校值（延迟、超时、重试、温度限值、各级顺序、种子），并从 `键 = 值` 文件读取；`tests/control_defaults.cfg` 是参考文件。未知的键、错误的值或相互矛盾的限值都会被拒绝。
- `transmitter_twin.hpp` 是一个确定性孪生：三个功率级（电源、激励器、功率放大器），带切换延迟，还有使射频静音的 FPGA 链路、心跳、联锁和一个温度传感器。试验台可注入故障：心跳丢失、联锁断开、传感器掉线、读数卡死或超出范围、冷却故障以及无法启动的级。孪生会统计任何不按顺序切换的级，而不是隐藏它。
- `supervisor.hpp` 按配置的顺序启动和停止各级，只要它所依赖的任何内容存在疑问，就让射频保持静音。上线需要两条命令：先使能待发，再启动；条件消失绝不会自行恢复射频。不可用的读数绝不会被当作零。

主机测试覆盖的场景：启动、使能与启动、带迟滞的射频禁止、联锁（运行中和启动中）、遥测丢失和短暂中断、传感器掉线（短和长）、传感器卡死和超出范围、冷却故障、启动重试及其上限、比超时更慢的级、停止的顺序、被拒绝的启动以及由种子复现。以上内容尚未在硬件上运行过。

## 🔧 当前内容

包含设备接口和模拟 FPGA 链路：启动时静音，可按请求静音，复位或心跳丢失时再次静音，并报告其心跳是否正常。还有发射机的主机端孪生模型（三个功率级，带延迟、心跳、联锁、温度传感器和可注入故障），以及按配置顺序启动、静音和停止它的监督器。配置文件采用严格读取（拒绝未知键和不一致的限值），并提供固定种子的确定性场景。仅为模拟，附带测试。监督器绝不会自行解除射频静音。它接受静音命令，也可通过仅在配置后才存在的 Linux 本地套接字接收（由一个模拟监管器程序提供服务）；另有参考振荡器的慢速驯服功能，默认关闭，在其参数确定之前无法启用。同一仿真中还有功放、其电源和射频测量的保护，由三个读数确认的静音，带保持功能的外部基准规则，默认关闭的恢复发射判定，以及控制寄存器的只读检查。没有保护或限值的监管器不会启动任何功率级。一个模拟监管器具有发射机状态，使能待发与启动是两条独立命令；它同样仅在仿真中运行。还有模拟的整机节点登记表，与射频没有任何通路。

仿真监控器还可以在市电中断后提议恢复（未启用时关闭）、经网络监视备用设备，并用黑匣子保存锁存故障前最后一分钟的记录。这些功能都不会解除保险或给出射频。

另外还仅在计算机上仿真了：CAN 总线的主机端、载板的 I2C 规则、两台设备之间的消息，以及让监督程序对接仿真 FPGA 的链路程序。当转换器模块过热或无法读取时，监督程序会使设备静音。从未获得过时间基准的设备可以待发，并给出告警；一个出厂时关闭的选项可拒绝这样做。

## 📊 项目状态

| 项目 | 状态 |
|---|---|
| 结构、测试与 CI | 🟡 |
| 功能 | 🟡 |
| 实体硬件验证 | 🔴 |

🟡 已开始，💡 计划中，🔴 未进行。

## 📂 仓库结构

```text
SYNWAVE-CONTROL/
├── .github/
│       # 工作流与模板
├── docs/
│       # 文档与插图来源
├── images/
│       # 横幅、图标和插图
├── include/
│       # 公共头文件
├── tests/
│       # 测试
├── tools/
│       # 仓库工具与校验器
├── README.md, README_deu.md, README_fra.md, README_ita.md
│   README_jpn.md, README_por.md, README_spa.md, README_zho.md
│       # 本文档的八种语言版本
├── CODE_OF_CONDUCT.md, CONTRIBUTING.md, SECURITY.md
│   SUPPORT.md
│       # 贡献、行为准则、安全与支持
├── .gitattributes, .gitignore
│       # Git 设置
├── CMakeLists.txt
│       # 构建配置
├── build-test.bat, build-test.sh, build.bat, build.sh
│   test.bat, test.sh
│       # 构建、测试和运行脚本
├── CHANGELOG.md
│       # 变更记录
├── LICENSE
│       # 许可证全文
└── synwave.project.json
        # 项目清单
```

<p align="center">
  <img src="images/repository-structure.svg" alt="仓库结构" width="100%">
</p>

## 🚀 快速开始

先校验仓库，再构建和测试。构建也会在 GitHub Actions 中运行。

```bash
python tools/synwave_ci_validate.py
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build --config Debug
ctest --test-dir build -C Debug --output-on-failure
```

## 🛡️ 安全

默认不发射任何信号。解除保险与配置相互独立，独立的硬件射频禁止具有最终决定权；过期或缺失的数据视为未知，绝不视为正常。在大多数国家，发射需要许可证。

## 🔗 相关仓库

**SYNWAVE** 由相互独立的仓库组成。每个仓库有自己的版本、测试和 README，完整列表如下：

* **[SYNWAVE-CORE](https://github.com/JuanenRac/SYNWAVE-CORE)** - SYNWAVE 的共享模型：其他仓库所依赖的契约和定义。
* **[SYNWAVE-DOCS](https://github.com/JuanenRac/SYNWAVE-DOCS)** - SYNWAVE 的公开文档，以及绘制品牌图形并生成所有仓库 README 的工具。
* **[SYNWAVE-SERVER](https://github.com/JuanenRac/SYNWAVE-SERVER)** - SYNWAVE 的服务器：客户端获取 API、状态和编排功能的唯一入口。
* **[SYNWAVE-STUDIO](https://github.com/JuanenRac/SYNWAVE-STUDIO)** - 用于在电脑上配置和操作 SYNWAVE 的 Web 应用。
* **[SYNWAVE-HMI](https://github.com/JuanenRac/SYNWAVE-HMI)** - 设备的本地控制台，运行在 ESP32-P4 触摸屏上。
* **[SYNWAVE-ANDROID](https://github.com/JuanenRac/SYNWAVE-ANDROID)** - 用手机或平板监控和控制 SYNWAVE 的 Android 应用。
* **[SYNWAVE-IOS](https://github.com/JuanenRac/SYNWAVE-IOS)** - 用于监控和控制 SYNWAVE 的 iPhone 应用，移植自 Android 版。
* **[SYNWAVE-WATCH-ANDROID](https://github.com/JuanenRac/SYNWAVE-WATCH-ANDROID)** - 在手腕上查看警报和简要状态的 Wear OS 应用。
* **[SYNWAVE-MEDIA](https://github.com/JuanenRac/SYNWAVE-MEDIA)** - 媒体接入：编码之前的信号源、缓冲、重采样和元数据。
* **[SYNWAVE-ENCODER](https://github.com/JuanenRac/SYNWAVE-ENCODER)** - SYNWAVE 项目自主开发的编码引擎。
* **[SYNWAVE-MUX](https://github.com/JuanenRac/SYNWAVE-MUX)** - 按广播标准进行复用，面向 FM 和 DAB。
* **[SYNWAVE-BROADCAST](https://github.com/JuanenRac/SYNWAVE-BROADCAST)** - 播出业务的排期与协调：配置档、连续性和故障切换。
* **SYNWAVE-CONTROL** (本仓库) - 服务与硬件之间的边界：抽象层、驱动和监督。
* **[SYNWAVE-FPGA](https://github.com/JuanenRac/SYNWAVE-FPGA)** - FPGA 设计：信号通路的实时部分及其硬件保护。
* **[SYNWAVE-RF](https://github.com/JuanenRac/SYNWAVE-RF)** - 射频控制：配置档、发射许可、校准数据和遥测。
* **[SYNWAVE-RF-ANALYZER](https://github.com/JuanenRac/SYNWAVE-RF-ANALYZER)** - 对从输出信号耦合出的采样进行采集和测量。
* **[SYNWAVE-HARDWARE](https://github.com/JuanenRac/SYNWAVE-HARDWARE)** - 载板设计文件：转换器、时钟、低电平射频和联锁。
* **[SYNWAVE-PA](https://github.com/JuanenRac/SYNWAVE-PA)** - FM 与 DAB 独立功放级及其滤波和散热的设计。
* **[SYNWAVE-POWER](https://github.com/JuanenRac/SYNWAVE-POWER)** - 电源、直流配电、保护和上电时序的设计。
* **[SYNWAVE-FIRMWARE](https://github.com/JuanenRac/SYNWAVE-FIRMWARE)** - 模块内控制器的固件：功放模块、电源和辅助监督器。
* **[SYNWAVE-OS](https://github.com/JuanenRac/SYNWAVE-OS)** - 计算模块的 Linux 镜像，包含服务、更新和恢复功能。
* **[SYNWAVE-INFRA](https://github.com/JuanenRac/SYNWAVE-INFRA)** - 交付：打包、签名、组件清单、部署和回滚。
* **[SYNWAVE-TOOLS](https://github.com/JuanenRac/SYNWAVE-TOOLS)** - 开发工具：校验器、诊断、日志分析和实验室辅助工具。
* **[SYNWAVE-TEST](https://github.com/JuanenRac/SYNWAVE-TEST)** - 面向整个生态系统的模拟器、一致性向量和测试台。
* **[SYNWAVE-SDK](https://github.com/JuanenRac/SYNWAVE-SDK)** - 供调用 SYNWAVE 公共 API 的程序使用的客户端库。
* **[SYNWAVE-UPDATER](https://github.com/JuanenRac/SYNWAVE-UPDATER)** - 在计算机上逐个查找、安装和更新 SYNWAVE 仓库，可使用命令行或支持八种语言的窗口。

## 👤 作者

**JuanenRac (Electro Hobby 3D)** · electrohobby3d@gmail.com

## 📄 许可证

参见 [LICENSE](LICENSE) (GPL-3.0-or-later).
