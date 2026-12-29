# ReviModal 進捗記録

## 2026-12-28

- 仕様書 v0.1（SPEC.md）の決定ポイント6点を、ご主人様がすべておすすめ通りで
  承認（名前 ReviModal／コード RVMD、モデル8種、Pickup はタイン／
  リード系のみ、トレモロ入り、32ボイス、起動時 001 Tine Piano）。
- 共通テンプレート `~/workspace/vst-template/` をコピーして開始
  （既存の SPEC.md は保持、SPEC-template.md と TEMPLATE-NOTES.md は
  プロジェクトに残していない）。プレースホルダ全置換、grep 残りゼロ。
  CMake は楽器設定（IS_SYNTH TRUE、NEEDS_MIDI_INPUT TRUE、VST3
  カテゴリ Instrument、AU タイプ kAudioUnitType_MusicDevice、
  バンドルID com.keiso.revimodal、バージョン 1.0.0）。
- ソース実装：
  - `Source/PluginDSP.h`：モーダル合成の中核。モデル8種
    （Tine Piano／Reed Piano／Marimba／Vibraphone／Kalimba／
    Music Box／Glockenspiel／Tubular Bell）、1ボイス最大16モードの
    減衰複素共振器、励振モデル（Mallet／Strike／Noise／ベロシティ）、
    音高による減衰時間変化、打鍵ごとの微小なばらつき、アタック
    ノイズ、タイン／リード系のみ Pickup 非線形（非対称 tanh＋
    1次ADAA、レイテンシ0）、Body（追加モード＋簡易EQ）、Damper＋
    CC64ペダル、トレモロ（CC1加算、エレピ系は左右逆相）、
    ピッチベンド±2半音、Width、Vel Sens、32ボイス＋最弱ボイス
    奪取、同音再打鍵フェード、PANIC。権利面の除外（共鳴、
    モーダル残響、録音励振、ピアノのダンパー共鳴、ハイハット
    判定）は SPEC §3 の通り守っている。
  - `Source/PluginProcessor.*`：楽器化（ONチェックボックス／
    バイパス／Mix なし、Output はプリセット・A/B 対象外）、
    サンプル精度の MIDI 処理、プログラムチェンジ PC0〜13＝
    ファクトリー／PC14以降＝ユーザー（ユーザープリセットは
    メッセージスレッドでキャッシュし、オーディオスレッドで
    ファイルIOをしない）、ファクトリープリセット14種
    （Output を除く全パラメーターを設定）。
  - `Source/PluginEditor.*`：820×460、モデル切替ボタン8個、
    信号の流れ順のノブ列（OUTPUT 右下）、暗い木目寄りパネル＋
    真鍮色アクセント、PANIC ボタン、プリセットメニューは
    テンプレートのボタン＋自前 PopupMenu 方式（再選択修正を
    維持）。
  - README をテンプレートの型で仕上げ（手順1〜5、実パス入り
    xattr、Automator 説明、Changelog、AGPLv3）。
- GitHub 反映・Mac ビルド・リポジトリ作成は未実施
  （ご主人様の別途指示待ち）。
- Linuxローカル検証（2026-12-28〜29、Release）：
  - VST3／Standalone／Test／Capture のフルビルド成功。
    （JUCE は既存プロジェクトの取得済みソースを再利用。
    ローカル環境の X11 ヘッダ不足は `~/workspace/x11-headers`
    を CPATH に足して回避。プロジェクト側の変更なし。）
  - DSPテスト全59項目合格（`Test/TestMain.cpp`）。内訳：
    共通骨格（プリセット数、無音、発音、スナップショット、
    A/B、ユーザープリセット、状態保存）、基音周波数
    （Tine／Marimba／Tubular Bell とも C4 で 262Hz）、
    基音 T60 実測 7.00 秒（表の値 7.0 秒）、Mallet／
    ベロシティで高域エネルギー比上昇、Strike 中央で
    偶数次モード抑制、ノートオフ／ペダル／同音再打鍵／
    ボイス奪取（40音→32ボイス）、Pickup バーク
    （高調波比 0.0097→0.0612、マリンバでは無効）、
    Decay／Damping／Body／Noise／Vel Sens の効き方向、
    トレモロ、Width、ピッチベンド、全パラメーター
    最小／最大で有限、44.1／96／192kHz、全14プリセットが
    Output 以外の全パラメーターを設定すること、
    エディタシーケンス（プリセット再選択で値が戻る、
    メニューを繰り返し開ける、キャンセルで無変更、
    現在プリセットにチェック）、プログラムチェンジ
    （ファクトリー／ユーザー）、PANIC。
  - 32ボイス（Tubular Bell、2秒レンダー）のCPU実測は
    1コアの約7〜15%（共有VMのため測定ごとにばらつく。
    最終実行では約6.8%）。
  - UIキャプチャ `ui-capture.png`（1640×920、旧ファイル削除後に
    再生成）を目視確認：溢れ・重なり・ラベル欠けなし、
    OUTPUT 右下、バージョン表示 v1.0.0 を右下隅で確認。
  - 検証中に直した点：Noise=0 のとき接触ノイズの
    エンベロープが減衰せずボイスが解放されない不具合、
    接触ノイズが弱すぎたためバンドパスを状態変数型に変更し
    音量を調整、単音フォルテのピークが 1.13 あったため
    モデルゲインを下げて約0.99に。
- 公開テキストにご主人様の実名を書かない（2026-12-29決定）。
  アップロード対象ファイル全体で実名 grep 0件を確認済み。
- GitHub 反映済み（keiso2026/revimodal-plugin、Public、14ファイル）。
  Mac ビルドは Actions 実行 #1 がランナー確保失敗2回ののち、
  2026-12-29 朝の3回目の試行で成功。成果物 ReviModal-macOS
  （12.5 MB、VST3／AU 入り、Info.plist 1.0.0）、最低 macOS 実測は
  Intel 10.13／Apple Silicon 11.0。
- ご主人様が DAW 動作確認し「結構気に入りました」（2026-12-29）。

## 2026-12-29 v1.0.1 修正

- プリセットメニューをサブメニュー階層形式に（カテゴリー：
  E.Piano／Marimba／Vibraphone／Kalimba／Music Box／
  Glockenspiel／Tubular Bell／User Presets。Save／Delete は
  トップ階層）。現在プリセットのチェック、再選択で再適用、
  メニューを繰り返し開ける、キャンセルで無変更は維持。
  モデルボタンの名前（TINE／REED等）は変更なし。
- ファクトリープリセットを14種→40種に増量し、番号はメニュー順に
  振り直し（プログラムチェンジ PC0〜39＝ファクトリー、
  PC40以降＝ユーザー。仕様フィックス前なので可とご主人様が明示）。
  E.Piano 内は Stage（タイン系）／Vintage（リード系）命名で
  「E.Piano」は付けない。型番だけの拝借（Stage 73、Stage Mark I、
  Suitcase 73、Grand CP、DX Bell、Vintage W200／W140）は
  ご主人様の明示指示で可。商品名は商標配慮で連想名に
  （Sticky Reed／Funk Clav／Bright Harpsi）。
  一覧：E.Piano 001〜021、Marimba 022〜025、Vibraphone 026〜028、
  Kalimba 029〜031、Music Box 032〜034、Glockenspiel 035〜037、
  Tubular Bell 038〜040（詳細は SPEC.md 5節）。
- Noise 値は全40種とも v1.0.0 の半分水準（6〜18。旧プリセット由来は
  正確に半分）。Noise 初期値も 25→12.5（001 Stage の値）。範囲と
  DSP の効き方は不変。理由：ざらつきが強く、リバーブをかけると
  ノイジーなところが目立つため（ご主人様の指摘）。
- バージョン 1.0.1。Linux ローカル確認（ビルド・テスト・UIキャプチャ）
  まで実施。Mac ビルドと GitHub 反映は別途指示待ち。
