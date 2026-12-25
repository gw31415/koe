# koe

マイクの声のピッチとフォルマントを変えて、仮想デバイス **Koe** から出す Mac 用のボイスチェンジャー。GUI はない。通話や配信のアプリで、マイクに「Koe」を選ぶ。

- `dsp/` 声の変換(Blood)
- `driver/` 仮想デバイス Koe.driver(出力へ書いた音を入力へ返すだけ)
- `cli/` `koe` 本体。マイクを読み、変換して Koe へ書く

## 組み立て

[Blood](https://github.com/anomalyco/blood) 0.0.23 と Xcode が要る。driver の署名には「Developer ID Application」の証明書が要る。

```sh
cd ~/ghq/local/koe
cli/build.sh       # cli/build/koe
driver/build.sh    # driver/build/Koe.driver
```

## 入れ方

coreaudiod を再起動するので、再生中や録音中の音が一度切れる。

```sh
sudo ditto driver/build/Koe.driver /Library/Audio/Plug-Ins/HAL/Koe.driver
sudo chown -R root:wheel /Library/Audio/Plug-Ins/HAL/Koe.driver
sudo killall coreaudiod
```

`koe` は `cli/build/koe` をそのまま使うか、PATH の通った場所へ写す。初回は、端末アプリにマイクの許可を求める画面が出る。

## 外し方

```sh
sudo rm -rf /Library/Audio/Plug-Ins/HAL/Koe.driver
sudo killall coreaudiod
```

## 使い方

```sh
koe --pitch 4 --formant 2   # 動き出す。Ctrl-C で終わる
```

- 値は半音で -12 から +12(小数も可)。省いた方は 0。
- 動いている間に別の端末で同じ形を打つと、値だけが変わる。省いた方は今のまま。
- `koe` だけなら、動いていれば今の値を表示し、動いていなければ 0 / 0 で動き出す。
- マイクは、既定の入力が実物ならそれ、仮想デバイスなら内蔵マイクを使う。

## 遅れの実測

内部の遅れは、Koe へ出す標本の時刻から、それに当たるマイクの標本の時刻を引いた値。

| 項目 | 値 |
|---|---|
| 内部の遅れ(実機) | 未測定 |
| アプリが読むまで(実機) | 未測定 |
| うち変換(dsp) | 3.00ms |
| 内部の遅れ(偽の装置での試験、48kHz・32 フレーム) | 中央値 6.66ms |

偽の装置の値は、バッファと時刻の進み方をこちらで決めたもので、実機の値ではない。
内蔵マイクは、これとは別にストリームの遅れ 2399 サンプル(約 50ms)を申告している。実際の遅れに含まれるかは未測定。

測るとき(Koe を入れたあと。`koe` は止めておく):

```sh
cli/measure/build/koe-measure list       # 装置と申告値
cli/measure/build/koe-measure internal   # 内部の遅れ
```

## 試験

```sh
(cd cli && blood test . --release)
driver/build.sh && driver/tests/run.sh
```
