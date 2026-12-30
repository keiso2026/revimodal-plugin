# ReviModal

Modal percussion and electric piano instrument. Eight struck-resonator
models - tine piano, reed piano, marimba, vibraphone, kalimba, music
box, glockenspiel and tubular bell - synthesised by modal synthesis:
each voice is a bank of damped resonators excited by a mallet/hammer
model (hardness, strike position, velocity), with a pickup
non-linearity for the electric piano models. No samples.

- 8 models, 32 voices, sample-accurate MIDI (sustain pedal CC64,
  mod wheel CC1 adds to tremolo depth, pitch bend +/-2 semitones,
  program change PC0-39 factory / PC40+ user presets)
- Mallet / Strike / Noise excitation, Decay / Damping / Body /
  Damper resonator controls, Pickup bark (electric piano models),
  tremolo, pitch-based stereo Width, Vel Sens, PANIC button
- 40 factory presets in category submenus, user preset save/delete
  ("User: <name>"), A/B comparison with A->B copy (persisted in the
  DAW project); the preset name gains a " *" suffix while the
  settings differ from the loaded preset

Factory presets (40, category submenus in the preset menu;
program change PC0-39 in this order, user presets PC40+):

- E.Piano: 001 Stage / 002 Soft Stage / 003 Bark Stage /
  004 Tremolo Stage / 005 Stage 73 / 006 Stage Mark I /
  007 Bell Stage / 008 Mellow Stage / 009 Suitcase 73 /
  010 Grand CP / 011 DX Bell / 012 Vintage / 013 Warm Vintage /
  014 Vintage W200 / 015 Vintage W200 Tremolo / 016 Vintage W140 /
  017 Growl Vintage / 018 Soft Vintage / 019 Sticky Reed /
  020 Funk Clav / 021 Bright Harpsi
- Marimba: 022 Marimba / 023 Soft Marimba / 024 Bright Marimba /
  025 Deep Marimba
- Vibraphone: 026 Vibraphone / 027 Slow Motor Vibraphone /
  028 Dry Vibraphone
- Kalimba: 029 Kalimba / 030 Soft Kalimba / 031 Bright Kalimba
- Music Box: 032 Music Box / 033 Old Music Box /
  034 Crystal Music Box
- Glockenspiel: 035 Glockenspiel / 036 Dark Bars /
  037 Bright Glockenspiel
- Tubular Bell: 038 Tubular Bell / 039 Deep Tubular Bell /
  040 Bright Tubular Bell

Formats: VST3 / AU / Standalone (JUCE 8.0.10).
Minimum macOS: Intel 10.13 or later / Apple Silicon 11 or later
(deployment target 10.13, verified with vtool after a Mac build).

Status: v1.0.6 source implemented, Mac build pending a separate instruction (v1.0.0, v1.0.2, v1.0.4 and v1.0.5 were built; v1.0.0 and v1.0.2 confirmed in a DAW). See SPEC.md and PROGRESS.md.

## 手順

### 1. Actions でビルドを実行する

- ファイルをアップロード（main ブランチへの push）すると自動でビルドが始まります
- 手動実行は、リポジトリの **Actions** タブ →「Build macOS plugin」→「Run workflow」

### 2. 成果物をダウンロードする

1. Actions タブで完了した実行（run）を開きます
2. ページ下部の **Artifacts** から `ReviModal-macOS` をダウンロードします（要GitHubログイン）
3. zip を展開すると、中に次の2つが入っています
   - `ReviModal.vst3`
   - `ReviModal.component`

### 3. Mac にインストールする

| ファイル | コピー先 |
|---|---|
| `ReviModal.vst3` | `~/Library/Audio/Plug-Ins/VST3/` |
| `ReviModal.component` | `~/Library/Audio/Plug-Ins/Components/` |

すでに古い版が入っている場合は、先に古い版を削除してからコピーしてください。

### 4. 隔離属性を外す（未署名ビルドのため必要）

そのままコピー＆ペーストで使えます。

```sh
xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/VST3/"ReviModal.vst3"
xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/Components/"ReviModal.component"
```


#### 毎回コマンドを入力しなくて済む方法（Automator のフォルダアクション）

一度設定しておくと、プラグインをコピー先フォルダへ入れた時点で隔離属性が自動で外れるので、上のコマンドを毎回入力しなくて済みます。

1. Automator を起動し、新規書類で「フォルダアクション」を選びます
2. 画面上部で、対象フォルダに `~/Library/Audio/Plug-Ins/VST3` を指定します
3. 左側のライブラリから「シェルスクリプトを実行」を右側へドラッグします
4. シェルは `/bin/bash`、**入力の引き渡し方法は「引数として」に変更**します（「stdinへ」のままだとファイル名が渡らず、動きません）
5. スクリプト欄に次を貼り付けます

```sh
for f in "$@"
do
    case "$f" in
        *.vst3|*.component)
            xattr -dr com.apple.quarantine "$f"
            ;;
    esac
done
```

6. 名前を付けて保存します（例：`VST3検疫解除`）
7. AU（`.component`）も使う場合は、対象フォルダを `~/Library/Audio/Plug-Ins/Components` にした同じフォルダアクションをもう1つ作ります

注意：このフォルダへ入れた `.vst3` / `.component` は、出所を問わず自動で隔離属性が外れます。自分でビルドしたものや、信頼できる入手先のものだけを入れてください。DAW で認識されないときは、上のコマンドを手動で実行してください。

### 5. DAW で確認する

1. Studio One などの DAW を起動します（起動時にスキャンされます）。すでに起動していた場合はプラグインの再スキャンを実行してください
2. インストゥルメント一覧に **ReviModal**（keiso 製）が表示されれば成功です
3. MIDIキーボードで発音すること、モデル切替ボタン8種、強弱（ベロシティ）で明るさが変わること、サスティンペダル、ピッチベンド、プリセット切替と再選択、A/B比較、PANICボタンを確認してください

## Changelog

### v1.0.6

- Voice-count readout in the middle of the preset row:
  "Voices n / 32    Peak p    Steals s". It shows the
  current polyphony, the highest count reached, and how
  many voices had to be stolen because all 32 were busy
  (the direct evidence that polyphony ran out). The text
  turns amber-red at the cap or after any steal; clicking
  the readout resets peak and steals so a fresh passage
  can be measured. The 32-voice limit itself is unchanged.
- Same-note re-strike rework: a soft re-strike over a
  still-louder held / pedal-held note now keeps the old
  voice ringing underneath (capped at 4 same-note voices)
  instead of fading it away in ~7 ms, which used to halve
  the sustain level; the new modes start in phase with
  the old vibration so the near-pure fundamental cannot
  phase-cancel. An old voice at or below the new strike
  level fades over ~40 ms, and release tails decay faster
  on each re-strike so weak-damper models (music box)
  stop stacking tails and eating polyphony.

### v1.0.5

- Electric-piano sustain rework (chosen by a listening
  comparison against a commercial physical-model electric
  piano): the two-stage fundamental decay is rebalanced
  (fast 25 % at T60 x0.20, slow 75 % at T60 x1.35) so the
  level no longer drops away after the attack; high modes
  ring 1.8x longer and the excitation corner is 1.6x higher
  so harmonics remain in the sustain; integer harmonics are
  partly restored; the body mode is reduced to 0.55x to tame
  the low end; a beating partner (at least 10 %) is kept
  across the whole range so the sustain undulates slightly.
  The PROTOTYPE trial panel is unchanged.

### v1.0.4

- Electric-piano structure rework (chosen by listening
  comparisons): integer harmonics in the tine/reed mode tables
  are reduced to about a quarter and the inharmonic cantilever
  modes carry the attack instead (a strong integer ladder read
  as a plucked string); the fundamental decay is now two-stage
  (fast component plus slower tail); the attack rise is an
  8 ms raised-cosine fade, closer to real hammer contact time
  than the near-instant rise.
- PROTOTYPE panel (temporary): four trial controls added in a
  strip on the right of the window - Contact Level
  (-40..+6 dB, default -12 dB), Contact Attack (0.1..20 ms,
  default 8 ms), Tone Level (-12..+6 dB, default 0 dB) and
  Tone Attack (0.1..20 ms, default 8 ms) - so the strike and
  the ring can be balanced by ear. These are trial-phase
  controls and may be removed once the values settle; they are
  excluded from factory/user presets, A/B snapshots and the
  preset-modified asterisk, like Output.

### v1.0.3

- Contact sound reworked: the white-noise burst (whose band-pass
  peak read as a separate pitched ping ahead of the fundamental,
  a double attack on electric-piano presets) is replaced by a
  bundle of six short-lived resonances at pitch-unrelated
  frequencies - the material "tok" of the strike. Frequencies
  scale with the model (small hard instruments higher), pitch and
  mallet hardness. The Noise knob still sets the amount, and its
  level was RMS-matched to the old burst, so preset values keep
  their meaning. Chosen by a listening comparison of four
  contact variants.
- Attack phase: modes now start leaning toward cosine phase
  (most for the fundamental and body mode, less for high modes),
  so the fundamental speaks together with the contact instead of
  swelling a quarter period later. A 0.8 ms raised-cosine fade
  keeps the onset click-free.

### v1.0.2

- Modified-preset indicator: while the current settings differ
  from the loaded preset, the preset name is shown with " *"
  appended (e.g. "001: Stage *"). Editing a parameter marks it,
  returning it to the preset value clears it, and Output-only
  edits never mark it (Output is outside presets). Works for
  user presets too ("User: <name> *").
- Low-register voicing: below C4 the excitation corner follows
  the pitch down (high modes are excited relatively less), high
  modes keep short decay times instead of ringing on, and a
  slightly detuned fundamental partner adds a slow beat. The
  fundamental itself tapers below a per-model start note -
  gently for the electric pianos, strongly for the small
  instruments (kalimba, music box, glockenspiel) below their
  real range - and a gentle 25 Hz output high-pass removes
  subsonic wobble. C4 and above are unchanged. A second
  listening pass (including an outside second opinion)
  found the 50-100 Hz tail still dragging, so the tapers
  were strengthened further, a per-voice model high-pass
  was added (35 Hz electric pianos up to 110-120 Hz for
  glockenspiel / music box), and the electric pianos' low
  fundamental sustain settles sooner.

### v1.0.1

- Preset menu is now a category submenu hierarchy (E.Piano /
  Marimba / Vibraphone / Kalimba / Music Box / Glockenspiel /
  Tubular Bell / User Presets), with Save/Delete at the top level.
- Factory presets expanded from 14 to 40 and renumbered in menu
  order (program change PC0-39, user presets PC40+). The electric
  piano presets use Stage (tine model) / Vintage (reed model)
  naming, including type-number-inspired variants (Stage 73,
  Suitcase 73, Grand CP, DX Bell, Vintage W200 / W140) and
  character presets (Sticky Reed, Funk Clav, Bright Harpsi).
- Noise values in every factory preset are at half the v1.0.0
  level (and the Noise parameter default is 25 -> 12.5): the
  contact noise was too grainy, especially into a reverb. The
  Noise range and DSP behaviour are unchanged, so raising the
  knob by hand works as before.

### v1.0.0

- First release. Modal synthesis instrument with 8 struck-resonator models (tine/reed electric piano, marimba, vibraphone, kalimba, music box, glockenspiel, tubular bell), excitation model, pickup bark, tremolo, 14 factory presets.

## Licence

AGPLv3. See LICENSE.
