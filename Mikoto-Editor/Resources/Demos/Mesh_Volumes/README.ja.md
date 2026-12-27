# メッシュの形のボリューム

メッシュの形をした煙ともやです。3匹のウサギ、壁の中にもやのあるティーポット、結び目があります。

Playを押して飛んでください。ギャラリーはパストレーシングで描かれ、カメラが止まっている間にきれいになります。

## ステーション

### やわらかい

入った光は、どの方向へも同じように進みます。湯気のように見えます。密度は0.65です。

### 煙

通す光より吸い込む光のほうが多いので、暗く見えます。2つ目のグリッドが密度にむらを作ります。

### 琥珀

青を取り去って赤を通すので、厚いところはオレンジ色になります。

### 中空のティーポット

モデルに壁があるので、もやはティーポットの壁の中だけにあります。見えるようにするには12倍の密度が必要です。

### 青い結び目

数式で作った結び目で、幅は128セルです。ウサギとティーポットは160セルです。

## エディターで試す

ボリュームを選んでマテリアルを開いてください。吸収、散乱、密度、光の進む向き( *異方性* )があります。*Cloud authoring*では*Closed mesh*レイヤーがモデルを指定し、**Bake cloudscape**で詰め直します。

## クレジット

- ウサギ: [Stanford Computer Graphics Laboratory](https://graphics.stanford.edu/data/3Dscanrep/)。研究と、この注記を付けての再配布は自由です。商用利用には許可が必要です。
- ユタ・ティーポット。結び目とギャラリーはこのデモのために作りました。
- フォント: Rajdhani、SIL Open Font License( `Assets/Fonts/OFL.txt` )。
- 参考: Alex Tardif、[GPU Tracing Participating Media](https://alextardif.com/ParticipatingMedia.html)、および[PBRT](https://pbr-book.org/4ed/Volume_Scattering/Media)。
