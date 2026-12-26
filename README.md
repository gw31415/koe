# koe

マイクの声のピッチとフォルマントを変えて、仮想デバイス **Koe** から出す Mac 用のボイスチェンジャー。GUI はない。通話や配信のアプリで、マイクに「Koe」を選ぶ。

- `dsp/` 声の変換(Blood)
- `driver/` 仮想デバイス Koe.driver(出力へ書いた音を入力へ返すだけ)
- `cli/` `koe` 本体。マイクを読み、変換して Koe へ書く

## 組み立て

[Blood](https://github.com/anomalyco/blood) 0.0.23 と Xcode が要る。driver の署名には「Developer ID Application」の証明書が要る。

```sh
cd ~/ghq/github.com/gw31415/koe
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

動き出すと、遅れを 2 つの数に分けて 1 行で出す。

```
遅れ: koe 6.7ms(実測) + マイク自体 51.0ms(装置の申告)
```

- **koe**: Koe へ出す標本の時刻から、それに当たるマイクの標本の時刻を引いた値。起動直後の中央値で、このあと最大 1ms 縮む。
- **マイク自体**: マイクの装置が申告する latency + safety offset + ストリームの latency。koe は測っていない。10ms を超えると注意を出す。内蔵マイクは大きく申告することがある。有線や USB のマイクだと短くなることがある。

| 項目 | 値 |
|---|---|
| koe(実機) | 未測定 |
| Koe へ出す時刻からアプリに届くまで(実機、koe の分に足す) | 0.65ms(アプリが 32 フレームで読むとき)/ 2.65ms(128)/ 10.66ms(512) |
| うち変換(dsp) | 3.00ms |
| koe(偽の装置での試験、48kHz・32 フレーム) | 中央値 6.66ms |
| マイク自体(この Mac の内蔵マイクの申告) | 約 51ms((0 + 50 + 2399) サンプル、48kHz) |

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
(cd cli && blood test . --release)
driver/build.sh && driver/tests/run.sh
```
