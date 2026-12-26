# Koe

Mac 用のリアルタイムボイスチェンジャー。Koe.app を開き、通話や配信アプリのマイクに **Koe** を選ぶ。Apple Silicon、macOS 15 以降に対応。

## インストール

```sh
brew install --cask gw31415/tap/koe
```

Koe.app、`koe` コマンド、仮想マイク Koe.driver が入る。ドライバーの導入と削除時は Core Audio が再起動し、録音や再生が一時的に途切れる。手動で同じバージョンのドライバーを導入済みの場合は `--adopt` を付ける。取り外すときは `brew uninstall --cask koe`。

[Releases](https://github.com/gw31415/koe/releases/latest) の ZIP からも使える。Koe.app を Applications に移して起動。ドライバーがなければ **Install…** を選び、macOS の管理者認証に従う。認証方法はシステムの設定による。マイクの使用を求められたら許可する。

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
- 先に起動した側が音声処理を担当する。CLI から起動した場合は Ctrl-C で停止する。
- マイクは既定の入力が実物ならそれ、仮想デバイスなら内蔵マイクを使う。

## ビルド

[Blood](https://github.com/anomalyco/blood) 0.0.23 と Xcode を使う。配布ビルドには Developer ID Application 証明書が必要。GUI のドライバー検証は配布元の Team ID に固定されている。

```sh
cli/build.sh       # CLI と計測ツール
driver/build.sh    # Koe.driver
app/build.sh       # 上記を含めて app/build/Koe.app を作る
app/release.sh <keychain-profile>  # Apple の公証と配布 ZIP
```

## 低遅延と音質

- マイクと Koe にはそれぞれ 16 フレームを要求する。装置の下限が大きければそれに合わせる。過負荷が続くときは段階的に倍にし、終了時に元に戻す。
- マイクの標本化周波数は 8〜96kHz、Koe の出力は 48kHz。窓付き sinc 補間で読み出し、96kHz 入力やフォルマントを上げるときは読み出し速度に合わせて高域の折り返しを抑える。
- 高い声をさらに上げるときは、音をつなぐ長さを周期に合わせて短くする。

## 遅れの実測

動き出すと、遅れを 2 つの数に分けて 1 行で出す。

```
Latency  4.8 ms  ·  Mic  51.0 ms reported
```

- **koe**: CoreAudio の入出力時刻から求めた遅れに、変換の固定遅延を足した値。起動時に取った余裕 1ms は、安定していれば約 2 秒で縮む。声の周期に合わせて読み出し位置が変わる分は含まない。
- **マイク自体**: マイクの装置が申告する latency + safety offset + ストリームの latency。koe は測っていない。10ms を超えると注意を出す。内蔵マイクは大きく申告することがある。有線や USB のマイクだと短くなることがある。

| 項目 | 値 |
|---|---|
| koe(実機、48kHz・16 フレーム、合成音) | 中央値 約 4.8ms |
| Koe へ出す時刻からアプリに届くまで(実機、koe の分に足す) | 0.65ms(アプリが 32 フレームで読むとき)/ 2.65ms(128)/ 10.66ms(512) |
| うち変換(dsp) | 2.50ms(48kHz で 120 サンプル) |
| koe(偽の装置での試験、48kHz・16 フレーム) | 中央値 4.50ms |
| マイク自体(この Mac の内蔵マイクの申告) | 約 51ms((0 + 50 + 2399) サンプル、48kHz) |

実機の内部遅延は、この Mac の内蔵マイクのコールバックで音声を合成音に差し替え、ピッチ +4・フォルマント +2 で 10 秒間測った。音がマイクに入ってから通話相手に届くまでの時間は未測定。
偽の装置の値は、バッファと時刻の進み方をこちらで決めたもので、実機の値ではない。
申告どおりの遅れが実際にあるかは未測定。

マイクの許可が無いと無音が届くことがある。起動から 3 秒間すべて 0 なら案内を出すので、システム設定 > プライバシーとセキュリティ > マイク で端末を許可する。

測るとき(Koe を入れたあと。`koe` は止めておく):

```sh
cli/measure/build/koe-measure list       # 装置と申告値
cli/measure/build/koe-measure internal   # 内部の遅れ
```

## 試験

```sh
(cd dsp && blood test . --release --show-output)
(cd cli && blood test . --release)
app/tests/run.sh
driver/build.sh && driver/tests/run.sh
```
