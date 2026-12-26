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
  <b>日本語</b> |
  <a href="README_zho.md">简体中文</a> |
  <a href="README_por.md">Português</a>
</p>

**サービスとハードウェアの境界。抽象化、ドライバー、監視を担当します。**

<p align="center">
  <img src="https://img.shields.io/badge/License-GPL%203.0--or--later-D90429.svg" alt="GPL-3.0-or-later">
  <img src="https://img.shields.io/badge/Language-C%2B%2B20-5E656E.svg" alt="Language: C++20">
  <img src="https://img.shields.io/badge/Version-0.0.6-D90429.svg" alt="Version: 0.0.6">
  <img src="https://img.shields.io/badge/Maturity-scaffolding-0B0B0D.svg" alt="Maturity: scaffolding">
</p>

---

**現状の正直な説明:** このリポジトリは初期段階です。実装されているのは以下に挙げる内容だけで、SYNWAVE の実機で動かしたものもありません。

---

## 📋 概要

| | |
|---|---|
| バージョン | `0.0.6` |
| 成熟度 | 初期段階 |
| 技術構成 | C++20 |
| 対象 | 演算モジュール上の Linux |
| ライセンス | GPL-3.0-or-later |
| テスト | 34 (`ctest`) |

## 📡 これは何か

サービスとハードウェアの境界。抽象化、ドライバー、監視を担当します。

SYNWAVE は、外部増幅器向けの小信号 RF 出力を持つデジタル FM（87-108 MHz）と DAB（174-230 MHz）の送信機・励振器のプロジェクトです。数値は設計目標であり、実測値ではありません。

## 🧩 アーキテクチャ

<p align="center">
  <img src="images/architecture.svg" alt="アーキテクチャ" width="100%">
</p>

サービスはこのリポジトリ経由でのみデバイスに届きます。ハードウェアがまだないため、全ドライバーに模擬版があります。

### ホスト上のツインとスーパーバイザー（シミュレーションのみ）

- `control_config.hpp` は、調整済みのすべての値（遅延、タイムアウト、再試行、温度の上限、段の順序、シード）を保持し、`キー = 値` 形式のファイルから読み込みます。`tests/control_defaults.cfg` が基準ファイルです。未知のキー、不正な値、矛盾する上限は拒否されます。
- `transmitter_twin.hpp` は決定論的なツインです。スイッチング遅延を持つ 3 つの電力段（電源、励振器、電力増幅器）、RF を消音する FPGA リンク、ハートビート、インターロック、温度センサー 1 つを備えます。試験台は、ハートビート喪失、インターロック開放、センサー脱落、固着または範囲外の読み値、冷却故障、起動に失敗する段といった故障を注入します。ツインは、順序を外れて切り替えられた段を隠さずに数えます。
- `supervisor.hpp` は設定された順序で各段を立ち上げ・立ち下げし、依存するものに疑いがあるときは常に RF を消音したままにします。送出には武装と起動の二つの命令が必要で、原因が解消しても RF は自動では戻りません。読み取れない値がゼロとして扱われることはありません。

ホストのテストが扱うシナリオ：起動、武装と起動、ヒステリシス付きの RF 抑止、インターロック（運転中と起動中）、テレメトリの喪失と短時間の中断、センサー脱落（短時間と長時間）、固着および範囲外のセンサー、冷却故障、起動の再試行とその上限、タイムアウトより遅い段、停止の順序、拒否された起動、シードからの再現性。これらはハードウェア上ではまだ動かしていません。

## 🔧 現時点の内容

デバイスインターフェースと、消音状態で起動し、要求に応じて消音でき、リセットやハートビート喪失で再び消音し、ハートビートが生きているかを報告する模擬 FPGA リンクがあります。さらに、送信機のホスト側ツイン（レイテンシ、ハートビート、インターロック、温度センサー、注入可能な故障を備えた3段の電力ステージ）と、設定された順序で起動・消音・停止を行う監視機能を備えます。設定ファイルは厳格に読み込まれ（未知のキーや矛盾する上限値は拒否）、固定シードの決定的なシナリオがあります。シミュレーションのみで、テスト付きです。監視機能が自分で RF のミュートを解除することはありません。ミュート命令を受け付け、設定した場合にのみ作られる Linux のローカルソケット経由でも受けられます（このソケットはシミュレーションのスーパーバイザープログラムが扱います）。基準発振器の緩やかな調整機能もありますが、既定では無効で、値が決まるまで有効にできません。同じシミュレーションに、電力増幅器とその電源と RF 測定の保護、3 つの読み取りで確認するミュート、ホールドオーバーを含む外部基準の規則、既定で無効の再開判定、制御レジスタの読み取り専用検査があります。保護や限界値のないスーパーバイザーは電力段を起動しません。シミュレーション上のスーパーバイザーは送信機の状態を持ち、武装と起動を別々の命令にします。これもシミュレーションのみです。装置内のノードの登録簿もシミュレーションしています。RF への経路はありません。

模擬スーパーバイザーは、停電後の再開の提案（有効にしない限りオフ）、ネットワーク経由の予備機の監視、ラッチされた故障の直前 1 分間のブラックボックス記録もできます。いずれもアーム操作や RF の出力はしません。

CAN バスのホスト側、キャリアボードの I2C 規則、2 台の機器間のメッセージ、そしてスーパーバイザーを模擬 FPGA に対して動かすリンクプログラムも、コンピューター上でのみ模擬しています。コンバーターモジュールが熱すぎる場合や読み取れない場合、スーパーバイザーは機器をミュートします。時刻基準を一度も得ていない機器は、アラーム付きで武装できます。出荷時オフのオプションでこれを拒否できます。

## 📊 プロジェクトの状況

| 項目 | 状態 |
|---|---|
| 構成、テスト、CI | 🟡 |
| 機能 | 🟡 |
| 実機での検証 | 🔴 |

🟡 着手済み、💡 予定、🔴 未実施。

## 📂 リポジトリ構成

```text
SYNWAVE-CONTROL/
├── .github/
│       # ワークフローとテンプレート
├── docs/
│       # ドキュメントと図の元データ
├── images/
│       # バナー、アイコン、図
├── include/
│       # 公開ヘッダー
├── tests/
│       # テスト
├── tools/
│       # ツールと検証スクリプト
├── README.md, README_deu.md, README_fra.md, README_ita.md
│   README_jpn.md, README_por.md, README_spa.md, README_zho.md
│       # この文書の 8 言語版
├── CODE_OF_CONDUCT.md, CONTRIBUTING.md, SECURITY.md
│   SUPPORT.md
│       # 貢献、行動規範、セキュリティ、サポート
├── .gitattributes, .gitignore
│       # Git の設定
├── CMakeLists.txt
│       # ビルド設定
├── build-test.bat, build-test.sh, build.bat, build.sh
│   test.bat, test.sh
│       # ビルド・テスト・実行用スクリプト
├── CHANGELOG.md
│       # 変更履歴
├── LICENSE
│       # ライセンス本文
└── synwave.project.json
        # プロジェクトマニフェスト
```

<p align="center">
  <img src="images/repository-structure.svg" alt="リポジトリ構成" width="100%">
</p>

## 🚀 はじめに

リポジトリを検査してから、ビルドとテストを行います。ビルドは GitHub Actions でも実行されます。

```bash
python tools/synwave_ci_validate.py
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build --config Debug
ctest --test-dir build -C Debug --output-on-failure
```

## 🛡️ 安全

既定では何も送信しません。アームは設定とは別の操作で、独立したハードウェアの RF 禁止が最終決定権を持ちます。古い値や欠けた値は不明であり、正常とは扱いません。多くの国で送信には免許が必要です。

## 🔗 関連リポジトリ

**SYNWAVE** は独立したリポジトリで構成されています。それぞれに固有のバージョン、テスト、README があります。全体は次のとおりです。

* **[SYNWAVE-CORE](https://github.com/JuanenRac/SYNWAVE-CORE)** - SYNWAVE の共通モデル。他のリポジトリが土台にする契約と定義です。
* **[SYNWAVE-DOCS](https://github.com/JuanenRac/SYNWAVE-DOCS)** - SYNWAVE の公開ドキュメントと、ブランド画像と全リポジトリの README を生成するツールです。
* **[SYNWAVE-SERVER](https://github.com/JuanenRac/SYNWAVE-SERVER)** - SYNWAVE のサーバー。API、状態、オーケストレーションについてクライアントが接続する唯一の窓口です。
* **[SYNWAVE-STUDIO](https://github.com/JuanenRac/SYNWAVE-STUDIO)** - コンピューターから SYNWAVE を設定・操作する Web アプリケーションです。
* **[SYNWAVE-HMI](https://github.com/JuanenRac/SYNWAVE-HMI)** - ESP32-P4 タッチディスプレイ上の、装置のローカル操作卓です。
* **[SYNWAVE-ANDROID](https://github.com/JuanenRac/SYNWAVE-ANDROID)** - スマートフォンやタブレットから SYNWAVE を監視・操作する Android アプリです。
* **[SYNWAVE-IOS](https://github.com/JuanenRac/SYNWAVE-IOS)** - SYNWAVE を監視・操作する iPhone アプリです。Android 版を移植したものです。
* **[SYNWAVE-WATCH-ANDROID](https://github.com/JuanenRac/SYNWAVE-WATCH-ANDROID)** - 手首でアラートと簡単な状態を確認する Wear OS アプリです。
* **[SYNWAVE-MEDIA](https://github.com/JuanenRac/SYNWAVE-MEDIA)** - メディアの取り込み。符号化の前段となる入力、バッファ、リサンプリング、メタデータを担当します。
* **[SYNWAVE-ENCODER](https://github.com/JuanenRac/SYNWAVE-ENCODER)** - プロジェクトで独自開発する SYNWAVE の符号化エンジンです。
* **[SYNWAVE-MUX](https://github.com/JuanenRac/SYNWAVE-MUX)** - 放送方式ごとの多重化を担当します。対象は FM と DAB です。
* **[SYNWAVE-BROADCAST](https://github.com/JuanenRac/SYNWAVE-BROADCAST)** - 放送サービスの編成と調整。プロファイル、継続性、切り替えを扱います。
* **SYNWAVE-CONTROL** (このリポジトリ) - サービスとハードウェアの境界。抽象化、ドライバー、監視を担当します。
* **[SYNWAVE-FPGA](https://github.com/JuanenRac/SYNWAVE-FPGA)** - FPGA 設計。信号経路のリアルタイム部分とハードウェア保護を担当します。
* **[SYNWAVE-RF](https://github.com/JuanenRac/SYNWAVE-RF)** - RF 制御。プロファイル、送信許可、校正データ、テレメトリを扱います。
* **[SYNWAVE-RF-ANALYZER](https://github.com/JuanenRac/SYNWAVE-RF-ANALYZER)** - 出力信号から結合して取り出したサンプルの取得と測定を担当します。
* **[SYNWAVE-HARDWARE](https://github.com/JuanenRac/SYNWAVE-HARDWARE)** - キャリア基板の設計ファイル。変換器、クロック、小信号 RF、インターロックを含みます。
* **[SYNWAVE-PA](https://github.com/JuanenRac/SYNWAVE-PA)** - FM と DAB を分けた電力増幅段と、そのフィルター・冷却の設計です。
* **[SYNWAVE-POWER](https://github.com/JuanenRac/SYNWAVE-POWER)** - 電源、直流配電、保護、電源投入順序の設計です。
* **[SYNWAVE-FIRMWARE](https://github.com/JuanenRac/SYNWAVE-FIRMWARE)** - モジュール内のコントローラー用ファームウェアです。増幅段、電源、補助監視を対象とします。
* **[SYNWAVE-OS](https://github.com/JuanenRac/SYNWAVE-OS)** - 演算モジュール用の Linux イメージ。サービス、更新、復旧を含みます。
* **[SYNWAVE-INFRA](https://github.com/JuanenRac/SYNWAVE-INFRA)** - 配布まわり。パッケージ化、署名、構成部品一覧、展開、切り戻しを担当します。
* **[SYNWAVE-TOOLS](https://github.com/JuanenRac/SYNWAVE-TOOLS)** - 開発ツール。検証、診断、ログ解析、実験室向けの補助を提供します。
* **[SYNWAVE-TEST](https://github.com/JuanenRac/SYNWAVE-TEST)** - エコシステム全体向けのシミュレーター、適合性テストベクトル、試験ベンチです。
* **[SYNWAVE-SDK](https://github.com/JuanenRac/SYNWAVE-SDK)** - SYNWAVE の公開 API を使うプログラム向けのクライアントライブラリです。
* **[SYNWAVE-UPDATER](https://github.com/JuanenRac/SYNWAVE-UPDATER)** - コンピューター上の SYNWAVE リポジトリを、コマンドラインまたは 8 言語のウィンドウから、1 プロジェクトずつ検出・インストール・更新します。

## 👤 作者

**JuanenRac (Electro Hobby 3D)** · electrohobby3d@gmail.com

## 📄 ライセンス

詳細は [LICENSE](LICENSE) (GPL-3.0-or-later).
