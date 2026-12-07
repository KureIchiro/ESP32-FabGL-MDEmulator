# MEGA DRIVE Emulator for ESP32: technical notes

## Picture and sound

- Each VDP line is written straight into FabGL's VGA line buffer (320×240, double-scanned to 640×480 at 59.94 Hz); there is no frame buffer. Each frame starts at the VGA vertical blank, so the picture does not tear. A frame that starts late is not drawn (at most two frames in a row).
- The lines are drawn on the other CPU core (the one that runs `loop()`, with the sound): the emulation copies the VDP state a line needs (up to 32 lines are queued) and goes on. When the queue is full, the emulation core draws queued lines itself instead of waiting. A VRAM or sprite-table change can show up to 32 lines early.
- Colours: the TTGO VGA32 has 2 bits per colour (64 colours); the top 2 of the Mega Drive's 3 bits are used. Shadow / highlight colours are shown as normal colours. The double-resolution interlace mode (448 lines) is shown as one field.
- The YM2612 (FM 6 channels + DAC) and the SN76489 are generated at 16384 Hz on the other core. The emulation queues the register writes with their time; the YM2612 timers run on the emulation side.

## CPUs and memory

- VRAM, Z80 RAM and 68000 RAM are put in the ESP32's internal RAM in this order (whatever does not fit goes to PSRAM). The ROM is loaded into PSRAM (4 MB, shared with other buffers: up to 28 Mbit).
- 68000 (m68kcore): one run loop with the program counter, clock count and opcode in local variables; the handlers are found through a two-level table. The most used handlers (chosen from the instruction counts of 20 games) are inside that loop in IRAM (about 97% of the executed instructions). ROM and 68000 RAM are read and written through page pointers. Short wait loops that only poll the VDP status or memory are fast-forwarded to the end of the line slice, with the same result as running them.
- Z80 (z80core): undocumented instructions and flags included; the main loop runs from IRAM.
- FabGL patch: the stock FabGL keeps its drawing routines in IRAM, and with them this sketch does not fit. The patched `displaycontroller.cpp` keeps them in flash; the patched `vgacontroller.cpp` does so only when a sketch defines `FABGL_VGA_DRAW_ATTR` empty (this sketch does, in `build_opt.h`), and the freed IRAM is used for the 68000. Both files stay under FabGL's GPLv3 (`fabgl_patch/LICENSE`).

## Interrupts

- The vertical interrupt is raised 788 master clocks into the first blanking line, so a line interrupt at the end of the last visible line is taken first. Until then the status register already shows the vertical interrupt flag.
- The line interrupt counter counts when each line is entered, and each line is drawn with the VDP state at its start. A line interrupt that is pending while the game turns line interrupts off is taken when they are turned on again. The Z80's vertical interrupt stays asserted until the Z80 takes it.

## Controller and saves

- The Serial1 adapter sends one byte at a time (0 = pressed; bits 0–3 = up/down/left/right, bits 4–6 = buttons 1–3, bit 7 = button 4). Player 2 is read in the same format from Serial2 (RX = GPIO34, `JOY2_RX`; -1 = pin not used). GPIO34 has no internal pull-up. The ports that are read are chosen with the boot menu item Joystick (NVS key `pad`, shared with the PC Engine: bit 0 = 1P, bit 1 = 2P, default 1P); a port that is not in use is drained and reads as released.
- States: `/MD/SAVE/<ROM name>_<slot>.sta`; the sound restarts from the next note after a load. Battery backup RAM (declared in the ROM header): `/MD/SAVE/<ROM name>.srm`, saved 2 seconds after the game writes it (not the switched backup RAM of ROMs over 2 MB). Button layout: `/MD/PAD.CFG`.
- PAL (50 Hz) games run at the NTSC frame rate.

## Build switches

At the top of `md_m68k.h` (MD_WAITSKIP), `m68kcore_config.h` (MD_M68K_STEP: the speed steps of m68kcore), `MegaDrive.ino` (MD_RENDER_SHARE, MD_RENDER_PLAN, MD_MAX_SKIP, MD_HINT_EARLY, MD_CAPTURE_EARLY, MD_VINT_FLAG, MD_VINT_DELAY) and `gwenesis_vdp.h` (MD_HINT_LATCH). The defaults are recommended.

---

# メガドライブ エミュレータ for ESP32: 技術的な説明

## 画面と音

- VDP の 1 ラインを FabGL の VGA の行バッファへ直接書きます(320×240 を縦横 2 倍にして 640×480・59.94Hz)。画面全体のバッファはありません。フレームは VGA の垂直帰線で始めるので絵が裂けません。遅れて始まったフレームは描きません(続けて 2 フレームまで)。
- ラインはもう一方の CPU コア(`loop()` のコア。音と同じ)で描きます。エミュレーションはそのラインが使う VDP の状態を写して(32 ライン分までためる)先へ進みます。ためる場所がいっぱいのときは、待つ代わりにエミュレーションのコアもたまったラインを描きます。VRAM・スプライトの表の変化が最大 32 ライン早く出ることがあります。
- 色: TTGO VGA32 は 1 色 2 ビット(64 色)なので、メガドライブの 1 色 3 ビットの上の 2 ビットを使います。シャドウ / ハイライトの色は普通の色で、縦が倍のインターレース(448 ライン)は 1 フィールド分で表示します。
- YM2612(FM 6 チャンネル + DAC)と SN76489 は、もう一方のコアで 16384Hz で作ります。エミュレーション側はレジスタの書き込みを時刻付きで積み、YM2612 のタイマーはエミュレーション側で数えます。

## CPU とメモリ

- VRAM・Z80 の RAM・68000 の RAM を、この順に ESP32 の内部 RAM に置きます(入らないものは PSRAM)。ROM は PSRAM(4MB。ほかのバッファと共用なので 28M ビットまで)に読み込みます。
- 68000(m68kcore): プログラムカウンタ・クロック数・命令をローカル変数に置いた 1 つのループで実行し、命令の処理は 2 段の表で探します。よく使う命令の処理(20 本のゲームで数えて選んだもの)はそのループの中にあって IRAM で動きます(実行される命令の約 97%)。ROM と 68000 の RAM はページのポインタで読み書きします。VDP の状態やメモリを読んで待つだけの短いループは、そのラインの区切りまで早送りします(結果は早送りしないときと同じ)。
- Z80(z80core): 非公開の命令やフラグも扱います。実行の本体は IRAM で動きます。
- FabGL の差し替え: 元の FabGL は描画の処理を IRAM に置くため、そのままではこのスケッチが入りません。差し替えた `displaycontroller.cpp` はその処理をフラッシュに置き、`vgacontroller.cpp` はスケッチが `FABGL_VGA_DRAW_ATTR` を空に定義したとき(このスケッチは `build_opt.h` で定義)だけフラッシュに置きます。空いた IRAM は 68000 に使います。どちらも FabGL と同じ GPLv3 です(`fabgl_patch/LICENSE`)。

## 割り込み

- V 割り込みは帰線期間の最初のラインに入って 788 マスタークロック後に出すので、最後の表示ラインの H 割り込みが先に受け付けられます。それまでの間も状態レジスタの V 割り込みの印は立っています。
- H 割り込みは各ラインに入るときに数え、各ラインはそのラインの始めの VDP の状態で描きます。保留中の H 割り込みは、ゲームが無効にしてから有効に戻したときに受け付けます。Z80 の V 割り込みは Z80 が受け付けるまで出したままにします。

## コントローラとセーブ

- Serial1 のアダプタからは 1 バイトずつ届きます(0 = 押下。bit0〜3 = 上下左右、bit4〜6 = ボタン 1〜3、bit7 = ボタン 4)。2P は同じ形を Serial2(RX = GPIO34、`JOY2_RX`。-1 = ピンを使わない)で受けます。GPIO34 には内部のプルアップがありません。読むポートは起動メニューの Joystick で選びます(NVS のキー `pad`。PC エンジン版と共通。bit0 = 1P、bit1 = 2P、既定 1P)。使わないポートは届いたデータを捨てて「押していない」にします。
- ステート: `/MD/SAVE/<ROM の名前>_<スロット>.sta`。読み込んだあとの音は次の音から鳴ります。バッテリーバックアップ RAM(ROM のヘッダに書いてあるもの): `/MD/SAVE/<ROM の名前>.srm`。ゲームが書き換えてから 2 秒後に保存します(2MB を超える ROM の切り替え式のものは除く)。ボタンの配置: `/MD/PAD.CFG`。
- PAL(50Hz)のソフトも NTSC のフレームの速さで動きます。

## ビルドスイッチ

`md_m68k.h`(MD_WAITSKIP)、`m68kcore_config.h`(MD_M68K_STEP: m68kcore の速さの段階)、`MegaDrive.ino`(MD_RENDER_SHARE、MD_RENDER_PLAN、MD_MAX_SKIP、MD_HINT_EARLY、MD_CAPTURE_EARLY、MD_VINT_FLAG、MD_VINT_DELAY)、`gwenesis_vdp.h`(MD_HINT_LATCH)の先頭にあります。既定のままをお勧めします。
