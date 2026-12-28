# ReviModal

Modal percussion and electric piano instrument. Eight struck-resonator
models - tine piano, reed piano, marimba, vibraphone, kalimba, music
box, glockenspiel and tubular bell - synthesised by modal synthesis:
each voice is a bank of damped resonators excited by a mallet/hammer
model (hardness, strike position, velocity), with a pickup
non-linearity for the electric piano models. No samples.

- 8 models, 32 voices, sample-accurate MIDI (sustain pedal CC64,
  mod wheel CC1 adds to tremolo depth, pitch bend +/-2 semitones,
  program change PC0-13 factory / PC14+ user presets)
- Mallet / Strike / Noise excitation, Decay / Damping / Body /
  Damper resonator controls, Pickup bark (electric piano models),
  tremolo, pitch-based stereo Width, Vel Sens, PANIC button
- 14 factory presets, user preset save/delete
  ("User: <name>"), A/B comparison with A->B copy (persisted in the
  DAW project)

Formats: VST3 / AU / Standalone (JUCE 8.0.10).
Minimum macOS: Intel 10.13 or later / Apple Silicon 11 or later
(deployment target 10.13, verified with vtool after a Mac build).

Status: v1.0.0 source implemented, Mac build not yet run. See SPEC.md and PROGRESS.md.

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

### v1.0.0

- First release. Modal synthesis instrument with 8 struck-resonator models (tine/reed electric piano, marimba, vibraphone, kalimba, music box, glockenspiel, tubular bell), excitation model, pickup bark, tremolo, 14 factory presets.

## Licence

AGPLv3. See LICENSE.
