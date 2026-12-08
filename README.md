# SEGA MEGA DRIVE / GENESIS Emulator for ESP32 (TTGO VGA32)

A Mega Drive / Genesis emulator for the LILYGO TTGO VGA32 (ESP32 + FabGL), based on Gwenesis by bzhxx.
Technical notes (how it runs, build switches) are in `TECHNICAL.md`.

[![ESP32 + FabGL + TTGO VGA32 + Mega Drive = ThunderForce3!!](https://img.youtube.com/vi/QP0EGrqoejI/0.jpg)](https://www.youtube.com/watch?v=QP0EGrqoejI)

> ⚠️ **Notice Regarding Development & Licenses**
>
> Most of the main source code is built and modified based on AI-generated code. Therefore, the developer does not completely grasp all internal logic and cannot answer detailed questions regarding source code specifications. Thank you for your understanding.
> Please refer to the header comments at the beginning of the source code for license details and agree to them before use.

## Credits & License

- **Emulation core**: Gwenesis by bzhxx (https://github.com/bzhxx/gwenesis; GPLv3 or later), as included in Retro-Gamer (GPLv3). Modified as listed in the header of `MegaDrive.ino`.
- **68000 CPU core**: m68kcore, written for this collection (MIT License, Copyright Kure Ichiro). Its results follow Musashi by Karl Stenerud (MIT License, https://github.com/kstenerud/Musashi).
- **Z80 CPU core**: z80core, written for this collection (MIT License, Copyright Kure Ichiro).
- **FM sound**: the YM2203/OPNA FM code of the PC-8801 emulator in this collection, used as the YM2612.
- **Graphics/audio engine**: FabGL by Fabrizio Di Vittorio (GPLv3).

This sketch as a whole is distributed under the GPLv3 (`LICENSE`), with its full source. m68kcore and z80core keep their MIT license notice.

## Build

- **Board Manager**: ESP32 by Espressif Systems (**v2.0.5 Recommended**). **Board**: `ESP32 Dev Module`.
- **Library**: FabGL v1.0.9, **with two files replaced** (required; otherwise the link fails with "iram0_0_seg overflowed"): copy `fabgl_patch/displaycontroller.cpp` over `FabGL/src/displaycontroller.cpp` and `fabgl_patch/vgacontroller.cpp` over `FabGL/src/dispdrivers/vgacontroller.cpp`. Other FabGL sketches keep working. Keep `build_opt.h` in the sketch folder.
- **PSRAM** (ON = `"Enabled"`, OFF = `"Disabled"`): With PSRAM ON, a software workaround for the chip errata is built in, and the speed drops by about 20%. With PSRAM OFF, the sketch enables PSRAM by itself without the workaround; this needs an ESP32 of chip revision 3 or later, so on other revisions a PSRAM OFF build does not start. Revision 3 or later with PSRAM OFF is recommended.
- **SD card pins**: choose MISO / MOSI with the boot menu item `SD` (MISO 2 / MOSI 12 = TTGO VGA32 and similar boards, MISO 35 / MOSI 12 = ORANGE ESPer and similar, MISO 35 / MOSI 2 = Switch Science FabGL board and similar; SCLK 14 and CS 13 on all). The choice is kept in the ESP32 (NVS, shared by all machines) and used from the next reset. If the SD card cannot be read, a pin selection screen appears (keyboard: Left/Right, Enter = save and restart). Until pins are chosen, the pins near the top of the `.ino` are used (TTGO VGA32). On the FabGL board, add jumpers 16 → 35 and 17 → 2.
- **EmuLauncher** (optional): a ready-built EmuLauncher and the `.BIN` files of all 9 machines are provided as assets on the [Releases](https://github.com/KureIchiro/ESP32-FabGL-EmuLauncher/releases) page, so it can be flashed without building (see the EmuLauncher README). To build it yourself, copy `emu_switch.h` and `partitions.csv` from the `EmuLauncher` folder into this sketch folder (see `EmuLauncher/README.md`).

## SD Card

```text
/MD/ROM/   .md / .gen / .bin / .smd  (sub-folders are fine; up to 28 Mbit = 3.5 MB)
/MD/SAVE/  states and battery backup RAM (made automatically)
```

## Controls

| | Keyboard | Controller (Serial1) |
|---|---|---|
| D-pad | Arrow keys | D-pad |
| A / B / C | Z / X / C | Button 1 / 2 / 3 |
| START | Enter | Button 4 |

- The controller adapter must be in its 1-controller 4-button mode. Player 2: connect a second adapter (also in 4-button mode) to GPIO34. Choose the adapters in use with the boot menu item `Joystick` (NONE / 1P / 2P / 1P+2P, default 1P; kept in the ESP32 and used at once). Set it to 1P+2P to use player 2. A port that is not in use is not read, so an unconnected (floating) pin cannot press buttons. From the next start, the controller that operates the boot menu and the ROM list follows this setting too (NONE = keyboard only).
- **F12**: pause / resume. **Shift + F12**: reset (back to the boot menu).
- **F9 / F10 / F11**: load state slot 2 / 1 / 0. **Shift + F9 / F10 / F11**: save.
- **Shift + F8**: horizontal sprite limit off / on (less flicker in some games).
- **Boot menu**: ROM (opens the ROM list), Buttons (A B C / C B A), Joystick (controllers in use), SD (SD card pins), Next (machine to start next, EmuLauncher only: Left/Right = choose, Enter = decide), Run. Up/Down = select, Enter = change / run (controller: up/down, left/right, button 1 or 4 = Enter).
- **ROM list**: Up/Down, PageUp/PageDown, Enter = choose / open folder, BackSpace = folder up, ESC = folder up (in the top folder: back to the menu) (controller: left/right = page, button 1 or 4 = Enter, button 2 = ESC).

## Limitations

- 3-button pad only. No cartridges with mappers or extra chips (SVP etc.), no EEPROM saves.
- Heavy scenes run slower than the real machine. Some games do not run correctly.

---

# SEGA メガドライブ / GENESIS エミュレータ for ESP32(TTGO VGA32)

LILYGO TTGO VGA32(ESP32 + FabGL)用のメガドライブ / GENESIS のエミュレータです。bzhxx さんの Gwenesis を元にしています。
技術的な説明(動き方、ビルドスイッチ)は `TECHNICAL.md` にあります。

> ⚠️ **開発・ライセンスに関するご注意**
>
> メインソースコードの大部分は AI 生成コードをベースに構築・改変しているため、開発者もすべてのロジックを完全に把握しているわけではありません。そのため、ソースコードの詳細な仕様や内部ロジックに関する質問にはお答えできかねます。あらかじめご了承ください。
> ライセンスの詳細な条件はソースコード冒頭のヘッダコメントを参照し、同意の上でご利用ください。

## クレジットとライセンス

- **エミュレーションのコア**: bzhxx さんの Gwenesis(https://github.com/bzhxx/gwenesis。GPLv3 以降)。Retro-Gamer(GPLv3)に入っていたものを使い、`MegaDrive.ino` の先頭に書いたとおりに変えています。
- **68000 CPU コア**: m68kcore。このシリーズのために書いたものです(MIT ライセンス、Copyright Kure Ichiro)。結果は Karl Stenerud さんの Musashi(MIT ライセンス、https://github.com/kstenerud/Musashi)に合わせています。
- **Z80 CPU コア**: z80core。このシリーズのために書いたものです(MIT ライセンス、Copyright Kure Ichiro)。
- **FM 音源**: このシリーズの PC-8801 版の YM2203/OPNA の FM を YM2612 として使っています。
- **グラフィック/オーディオエンジン**: Fabrizio Di Vittorio さんの FabGL(GPLv3)。

このスケッチ全体を GPLv3 で、ソースごと配ります(`LICENSE`)。m68kcore・z80core には MIT ライセンスの表示をそのまま残しています。

## ビルド

- **ボードマネージャ**: ESP32 by Espressif Systems(**v2.0.5 推奨**)。**ボード**: `ESP32 Dev Module`。
- **ライブラリ**: FabGL v1.0.9。**ファイルを 2 つ差し替えてください**(必須。そのままではリンクで「iram0_0_seg overflowed」になります): `FabGL/src/displaycontroller.cpp` を `fabgl_patch/displaycontroller.cpp` で、`FabGL/src/dispdrivers/vgacontroller.cpp` を `fabgl_patch/vgacontroller.cpp` で上書きします。ほかの FabGL のスケッチもそのまま動きます。`build_opt.h` はスケッチのフォルダから消さないでください。
- **PSRAM**（ON = `"Enabled"`、OFF = `"Disabled"`）: PSRAMをONにするとソフトでのエラッタ対策が入り、20%程度速度が低下します。PSRAMをOFFにするとソフトでPSRAMを有効にし、エラッタ対策は入りません。但し、ESP32のリビジョンが3以降でないと不具合が発生するため、それ以外のリビジョンでは起動しなくしてあります。リビジョン3以降のESP32でPSRAMをOFFにすることをお勧めします。
- **SD カードのピン**: 起動メニューの「SD」で MISO / MOSI のピン番号を選びます（MISO 2・MOSI 12 = TTGO VGA32 など、MISO 35・MOSI 12 = ORANGE ESPer など、MISO 35・MOSI 2 = スイッチサイエンスの FabGL 開発ボードなど。SCLK 14・CS 13 は共通）。ESP32 の中（NVS。全機種共通）に保存し、次のリセットから使います。SD カードが読めないときはピンを選ぶ画面が出ます（キーボードの ←→、Enter = 保存して再起動）。選ぶまでは `.ino` の先頭近くのピン（TTGO VGA32）を使います。FabGL 開発ボードでは 16 → 35、17 → 2 にジャンパしてください。
- **EmuLauncher**（使うときだけ）: EmuLauncher は[リリース](https://github.com/KureIchiro/ESP32-FabGL-EmuLauncher/releases)にビルド済みのものと 9 機種分の `.BIN`（アセット）を用意しているので、ビルドしなくても書き込めます（手順は EmuLauncher の README）。自分でビルドするときは、`EmuLauncher` のフォルダの `emu_switch.h` と `partitions.csv` を、このスケッチのフォルダにコピーします(`EmuLauncher/README.md`)。

## SD カード

```text
/MD/ROM/   .md / .gen / .bin / .smd(フォルダに分けてもよい。28M ビット = 3.5MB まで)
/MD/SAVE/  ステートとバッテリーバックアップ RAM(自動で作ります)
```

## 操作

| | キーボード | コントローラ(Serial1) |
|---|---|---|
| 方向 | 矢印キー | 方向 |
| A / B / C | Z / X / C | ボタン 1 / 2 / 3 |
| START | Enter | ボタン 4 |

- コントローラのアダプタは 1 コン 4 ボタンのモードにしてください。2P は、2 台目のアダプタ(これも 4 ボタンのモード)を GPIO34 につなぎます。使うアダプタは起動メニューの「Joystick」で選びます(NONE / 1P / 2P / 1P+2P。既定は 1P。ESP32 に保存し、すぐ効きます)。2P を使うときは 1P+2P にしてください。使わないポートは読まないので、つないでいないピンが浮いてボタンが勝手に押されることはありません。起動メニューと ROM の一覧を操作するコントローラも、次の起動からこの設定に従います(NONE ならキーボードだけ)。
- **F12**: 一時停止 / 再開。**Shift + F12**: リセット(起動メニューに戻る)。
- **F9 / F10 / F11**: ステートのスロット 2 / 1 / 0 を読み込む。**Shift + F9 / F10 / F11**: 保存。
- **Shift + F8**: スプライトの横の枚数制限を外す / 戻す(ちらつきが減るゲームがあります)。
- **起動メニュー**: ROM（ROM の一覧を開く）、Buttons（ボタンの配置 A B C / C B A）、Joystick（使うコントローラ）、SD（SD カードのピン）、Next（次に起動する機種。EmuLauncher を使うときだけ。←→ で選び Enter で決める）、Run。↑↓ = 選択、Enter = 変更 / 実行(コントローラは上下・左右、ボタン 1 か 4 = Enter)。
- **ROM の一覧**: ↑↓、PageUp / PageDown、Enter = 選ぶ / フォルダに入る、BackSpace = 上のフォルダ、ESC = 上のフォルダ(いちばん上のフォルダではメニューに戻る)(コントローラは左右 = ページ、ボタン 1 か 4 = Enter、ボタン 2 = ESC)。

## できないこと

- 3 ボタンのパッドだけです。マッパーや追加のチップ(SVP など)のあるカートリッジ、EEPROM のセーブには対応していません。
- 重い場面は実機より遅くなります。正しく動かないソフトもあります。
