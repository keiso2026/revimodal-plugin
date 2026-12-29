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
- バージョン 1.0.1。Linux ローカル確認（ビルド・テスト63項目・
  UIキャプチャ）済み。2026-12-29 に GitHub 反映（変更8ファイル）と
  Mac ビルド実施。macos-15-intel はランナー確保失敗2回のため
  ワークフローを macos-26-intel に切り替え、Actions 実行 #5 で成功
  （7m26s）。成果物 ReviModal-macOS 12.6 MB、VST3／AU 入り、
  Info.plist 1.0.1、最低 macOS 実測 Intel 10.13／Apple Silicon 11.0。
  DAW 確認待ち。

## 2026-12-29 v1.0.2 修正

- プリセット変更表示（ご主人様の依頼、全プラグイン共通の
  決まり）：読み込んだプリセットと現在の設定が異なる間、
  プリセット名の後ろに「 *」を付ける（例：「001: Stage *」
  「User: 名前 *」）。判定は現在値とプリセット値の比較
  （正規化値、許容誤差1e-4）。対象はプリセットが設定する
  全パラメーター（Model含む）で、Outputとプリセット選択
  自体は対象外。手で元の値に戻せば消え、再選択で再適用
  しても消え、ユーザープリセット保存直後は付かない。
  A/B切替・DAWオートメーション・プロジェクト再読込でも
  比較結果に従う。実装：プロセッサが参照値
  （getFactoryPresetReference／getUserPresetReference）と
  比較（currentSettingsMatchReference）を提供し、工場
  プリセット値は適用と参照で共通テーブル化。エディタは
  タイマーで表示を更新。共通テンプレートにも同じ仕組みを
  入れ、TEMPLATE-NOTES.mdに仕様を追記（既存プラグインは
  各PROGRESS.mdに保留登録して次回更新時に折り込む）。
- 低音域の改善（ご主人様の試聴指摘「高音は良いが低音が
  嘘っぽい」「低音が出過ぎて現実離れしている」）：C4より
  下で、励振スペクトルの境目を音程に連動させて下げ
  （約1.2オクターブ／オクターブ）、減衰の長伸ばしを
  モード次数で配分（基音は長く、高い倍音は早く消える）、
  9セントずらした基音パートナーを最大20%混ぜてうなりを
  足した（1ボイスあたりモード1つ追加）。基音は持ち上げず、
  モデルごとの低域テーパー（ModelDefのlowTaperStart／
  lowTaperPerOctave）で抑える：エレピはC3から0.8倍／
  オクターブ、マリンバはC2から0.75倍、ヴィブラフォンは
  C3から0.65倍、カリンバはG3から0.5倍、Music Boxは
  C4から0.45倍、GlockenspielはC4から0.5倍、Tubular Bellは
  G2から0.85倍でハム（比率0.5）はテーパーを1/3だけ受ける。
  基音に重なるbodyモードはC3以下でさらに弱める
  （0.55倍／オクターブ）。出力段に25Hzハイパス（1次DC
  ブロッカー）を追加し超低域のうねりを切る。C4以上は
  従来通り（ハイパスを除く）。パラメーター追加・変更なし。
  測定：高次モード（比率4以上）エネルギー比はアタックで
  タインC2 1.83%／C4 1.28%、比率4.16モードのT60はC2で
  0.41秒、基音T60はC2で約10.9秒、基音レベル比C2/C4は
  タイン0.91／マリンバ1.55／ヴィブラフォン0.72／カリンバ
  0.54／Music Box 0.32／Glockenspiel 0.45／Tubular Bell 1.07
  （Body込み、ピックアップなし）、40Hz以下エネルギー比は
  C2で基音比0.01%未満。
  試聴用WAV：revimodal-v102-stage-low.wav／
  revimodal-v102-stage-high.wav／revimodal-v102-vintage-low.wav／
  revimodal-v102-vintage-high.wav（同じフレーズの低音域と
  2オクターブ上）と、長く伸ばす低音単音の
  revimodal-v102-stage-low-long.wav／
  revimodal-v102-vintage-low-long.wav（C2・A1・E1）、
  revimodal-v102-kalimba-low-long.wav／
  revimodal-v102-musicbox-low-long.wav（C3・G2・C2）。
  共通ゲインで正規化。
- 低域の二段目調整（同日、試聴WAVをGeminiにも聞かせた
  第二意見を受けてご主人様が承認）：Geminiの評価は
  「中高音は非常にリアルだが低音とキャラクターが違う、
  50〜100Hzの低域エネルギーが強すぎ、カリンバ／
  オルゴールは完全に過剰で80〜150Hz以下を切るべき」。
  対応：モデル別テーパーを一段強く（エレピ D3から
  0.68倍／オクターブ、マリンバ D2から0.7倍、ヴィブラ
  フォン D3から0.58倍、カリンバ A3から0.38倍、Music Box
  D4から0.34倍、Glockenspiel D4から0.38倍、Tubular Bell
  A2から0.8倍。テーパー下限0.12→0.05、bodyモードの
  追加テーパー0.55→0.4倍／オクターブ）、ボイスごとに
  モデル別ハイパス（2次、エレピ35Hz／マリンバ・
  Tubular Bell 30Hz／ヴィブラフォン45Hz／カリンバ90Hz／
  Glockenspiel 110Hz／Music Box 120Hz）を追加、エレピ系は
  低音の基音・bodyモードの減衰長伸ばしを0.55乗に抑えて
  持続を早く収める（他モデルは0.8乗）。
  測定の前後（基音レベル比C2/C4、Body込み）：タイン
  0.91→0.65、マリンバ1.55→1.27、ヴィブラフォン
  0.72→0.51、カリンバ0.54→0.13、Music Box 0.32→0.05、
  Glockenspiel 0.45→0.08、Tubular Bell 1.07→0.95。
  タイン基音T60（C2）10.9秒→8.8秒、高次モード
  エネルギー比C2 1.83%→3.05%（基音を抑えたため比率は
  上昇、絶対レベルは不変）、40Hz以下エネルギー比は
  引き続き基音比0.01%未満。試聴WAV8本を同名で再生成
  （共通ゲイン正規化）。
- バージョン 1.0.2。Linux ローカル確認（ビルド・テスト
  90項目・UIキャプチャ）済み。Mac ビルドと GitHub 反映は
  別途指示待ち。
