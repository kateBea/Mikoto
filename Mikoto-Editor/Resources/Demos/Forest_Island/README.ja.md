# 森の島

10平方キロメートルの島です。高さ325メートルの尾根、6,750本の木、湖、22 kmの道路、そして周りの海があります。*Tanegashima Highlands*は同じ考えを4倍の大きさにしたものです。

Playを押して飛んでください。1単位は1メートルです。

## ステーション

### 草原の縁

木のところまで草が続きます。草はGPU上で1平方メートルあたり48本生え、花や茂みや岩に場所を譲ります。

### 湖

下の地面がゆがんで見える静かな水です。岸には泡、底には光の模様があります。

### 海岸の道

道路は地面に沿うメッシュで、路肩には草が生えません。

### 山々

形は、尾根と谷が削り出されたハイトマップから作られます。岩、森の地面、草は高さと傾きに応じて混ざります。

### 森の上

モミの木は、幹と葉が1つのモデルです。小さく見えるほど簡単なモデルになり、最後は画像になります。どれが描かれているかは*Try it*で見られます。

## エディターで試す

- 地形を選ぶと、地形パネルの*Generate*、*スカルプト*、*ペイント*で編集できます。レイヤーはインスペクターにあります。
- ハイトマップは`Assets/Textures/Forest_Island_Eroded_Height.png`です。灰色の値が高さで、黒は-40 m、白は510 mです。
- 木を選び、*詳細レベル (LOD)* の*遠景カード*を見てください。遠くで木の代わりになる画像です。シーンを初めて開いたときに撮影されます。
- 雲、風、もや、2つの水面は、それぞれ独立したアクターです。

## クレジット

- モミの木: LOLIPOPの[Realistic fir trees pack](https://sketchfab.com/3d-models/realistic-fir-trees-pack-lods-gameready-f58e8b6d733e4b0586e5b7db847b89e7)、[CC BY 4.0](https://creativecommons.org/licenses/by/4.0/)。
- そのほかの植物と岩: `../Shared/Vegetation/Island/ATTRIBUTION.txt`。
- 地面: Rob Tuytelの[Forest Ground 01](https://polyhaven.com/a/forrest_ground_01)、Poly Haven、CC0。岩: Rock063、[ambientCG](https://ambientcg.com/view?id=Rock063)、CC0。
- ハイトマップ: `Assets/Textures/Forest_Island_Height.attribution.txt`。
- Toni Macaroniの[森](https://youtu.be/uR5EvBWxN14)を参考にしました。
