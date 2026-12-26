# Koe

Mac 用のリアルタイムボイスチェンジャー。仮想デバイス **Koe** に再生した音をドライバーが変換し、同じ名前の仮想マイク **Koe** から取り出せる。Apple Silicon、macOS 15 以降に対応。

## 音声のつなぎ方

1. Koe.app を起動して、メニューバーで Pitch と Formant を調整する。
2. AudioRouter などで、変換したいマイクの音を出力デバイス **Koe** に送る。
3. 通話・配信アプリではマイクに **Koe** を選ぶ。自分の声も聞きたいときだけ、Koe の音をヘッドフォンに戻す。

Koe は物理マイクを直接開かず、macOS の既定の入力を変更しても変換元は変わらない。複数の音源を送った場合はミックスした音を一度だけ変換する。マイクのアクセス許可が必要なのは、マイクを読む AudioRouter や通話アプリの側。

### AudioRouter でヘッドセットに戻す例

`~/.config/audiorouter/config.toml` に以下の経路を設定して `audiorouter run` を実行する。`audiorouter dashboard` は設定用。同名の入出力が別デバイスになっている USB ヘッドセットでは、方向別にデバイスを開く修正版の AudioRouter が必要。

```toml
[[routes]]
from = "Razer Kraken X USB"
from_channels = [1]
to = "Koe"
to_channels = [1]

[[routes]]
from = "Koe"
from_channels = [1, 1]
to = "Razer Kraken X USB"
to_channels = [1, 2]
gain_db = -12.0
```

2 本目はモニター用。最初は小さめの音量で確認する。Koe の音を Koe 自身に送り返すとフィードバックが発生する。

Koe.app 0.4.8 を /Applications に置いて対応版の AudioRouter を起動すると、この 2 本の経路で `Inline` が自動的に有効になる。ヘッドフォン用の音声は、マイクの入力直後にアプリ同梱の署名済みライブラリで変換する。通話アプリは引き続き仮想マイク Koe を選ぶ。通話用とモニター用の変換処理は独立しており、それぞれ 1 回だけ変換する。ピッチとフォルマントの変更はモニターにも反映される。

複数のマイクや別アプリから Koe に同時に音を送る場合、またはライブラリを利用できない場合は、ドライバーが合成した音声をモニターする。通話アプリが Koe を読み取るだけなら `Inline` は維持される。

ドライバー経由の直接モニターは AudioRouter 0.3.0 以降が対応する。TUI に `Direct` と表示される間は、変換済みの最新ブロックを通常より 1 周期早く返す。48 kHz・15 フレームなら約 0.31 ms 短縮できる。通話・録音アプリにも同じ音声が届く。録音側のバッファが大きく、読み出しが細分化されても、短縮するフレーム数は変えない。変換が間に合わない場合は音の反復を避けるため通常のタイミングに戻し、クライアントが停止したときに再判定する。

ドライバーは汎用の `dmon` プロパティ（DM02）で要求を受け付ける。音声は Core Audio の入力経由で渡し、プロパティには音声を含めない。

## インストール

```sh
brew install --cask gw31415/tap/koe
```

Koe.app、`koe` コマンド、仮想マイク Koe.driver が入る。ドライバーの導入と削除時は Core Audio が再起動し、録音や再生が一時的に途切れる。手動で同じバージョンのドライバーを導入済みの場合は `--adopt` を付ける。取り外すときは `brew uninstall --cask koe`。

[Releases](https://github.com/gw31415/koe/releases/latest) の ZIP からも使える。Koe.app を Applications に移して起動。旧版の Koe を終了し、ドライバーが未導入または旧版なら **Install…** を選び、macOS の管理者認証に従う。このバージョンには Koe.driver 0.3.7 以降が必要。

## メニューバー

画面上部の波形アイコンから設定を開く。通常のウィンドウと Dock アイコンはなく、メニューを閉じても変換は続く。**Quit Koe** で終了する。

**Launch at Login** をオンにすると macOS へのログイン時に起動する。初期状態はオフ。承認を求められたら **Approve in Login Items…** でシステム設定を開く。この項目は macOS が管理する。

## 設定

**Pitch** と **Formant** を上下にドラッグするとリアルタイムで反映される。ダブルクリックで 0 に戻る。両方とも −12〜+12 半音。

- **Reload** (⌘R) で設定ファイルを読み直す。ファイルや項目がない場合は 0。読み込みに失敗した場合は現在の値を維持する。
- **Save** (⌘S) で現在の 2 つの値を保存する。ファイル全体を書き直すのでコメントは残らない。

`~/.config/koe` ディレクトリがあれば、その中の `config.toml` を優先する。なければ `$XDG_CONFIG_HOME/koe/config.toml` を使う。環境変数が未設定または相対パスなら `~/.config/koe/config.toml`。Finder から起動したアプリはシェル固有の環境変数を引き継がないことがある。

```toml
pitch = 4.0
formant = 2.0
```

トップレベルの数値 2 項目に対応する。未知のキー、重複、範囲外の値はエラーになる。

## CLI

```sh
koe --pitch 4 --formant 2
```

- 起動時は設定ファイルを読み、指定した引数だけを上書きする。ファイルへの保存は GUI の Save で行う。
- すでに GUI または CLI が動作中なら指定した値だけを変える。`koe` だけで現在値を表示する。
- 先に起動した側がドライバーに値を送る。CLI から起動した場合は Ctrl-C で停止する。
- 制御を停止すると仮想マイクは無音になる。制御プロセスが異常終了した場合も最後の更新から 5 秒で無音になる。

## ビルド

[Blood](https://github.com/anomalyco/blood) 0.0.23 と Xcode を使う。配布ビルドには Developer ID Application 証明書が必要。GUI のドライバー検証は配布元の Team ID に固定されている。

```sh
cli/build.sh       # CLI と計測ツール
driver/build.sh    # Koe.driver
app/build.sh       # 上記を含めて app/build/Koe.app を作る
app/release.sh <keychain-profile>  # Apple の公証と配布 ZIP
```

## 音声処理と遅延

- 48 kHz、モノラル。Core Audio の `WriteMix` で変換し、`ReadInput` は変換済みのリングバッファを読む。読み手の数で変換回数は変わらない。
- 基音の探索範囲は約 65〜1,200 Hz。約 500 Hz 以上は元の波形で候補を再評価し、強い倍音と基音を区別する。直前の周期にも十分な相関がある場合、倍周期への切り替えを最大約 8 ms 保留し、一瞬だけ音高が半分になるのを防ぐ。
- 有声音では直前の 1 周期から基音・第 2 倍音・第 3 倍音を取り出し、Pitch に合わせて別に合成する。Formant を変えたときにも低い倍音の強さを保つためで、母音の共鳴を動かせるように 400〜600 Hz でこの処理を徐々に弱める。追加の先読みはない。
- Pitch が決める合成周期と、Formant の倍率で読み出した 1 周期との差に応じて、粒の減衰と音量・中域の補正を連続的に変える。両者が同じ倍率ならこれらの補正を加えない。
- フォルマントを上げた有声音では、保護した低次倍音を除いた音の 1 kHz 付近を抑え、1.85 kHz 付近を少し補う。1 kHz 付近が母音の主な共鳴になっているときや、上の帯域がすでに強いときは補正を控える。入力と出力の基音のうち高い方が 300〜500 Hz の間で補正を徐々に弱める。
- 変換の固定遅延は 88 サンプル（約 1.83 ms）。マイク、ルーティング、再生機器の遅延は別に加わる。ピッチやフォルマントに伴う読み出し位置の変動はこの値に含まれない。ピッチ 0 でフォルマントを上げるときは、合成位置が声門マークに一致する粒を、すでに入力済みの範囲で可能な限り新しい位置から読む。
- 装置の申告値は `cli/measure/build/koe-measure list` で確認できる。マーカー試験は外部への経路を停止し、Koe の Pitch と Formant を両方 0 にしてから `koe-measure mark` と `koe-measure read 256` を別々の端末で実行する。

## 試験

```sh
(cd dsp && blood test . --release --show-output)
(cd cli && blood test . --release)
app/tests/run.sh
driver/build.sh && driver/tests/run.sh
```
