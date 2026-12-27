# 種子島の高地

40平方キロメートルの島です。山々、27,000本の木、湖、道路、そして周りの海があります。Mikotoのレンダラーの性能もここで測っています。

Playを押して飛んでください。1単位は1メートルです。

## ステーション

### 草原の縁

測定はここから始まります。地平線まで、すべて本物のジオメトリか、それを写した画像です。

### 湖

岸に泡のある静かな水です。水を通して見える地面がゆがみます。

### 海岸の道

道路は地面の上に敷いたメッシュで、路肩が継ぎ目を隠しています。

### 山々

島で一番高い場所です。形は1,025×2,049点のハイトマップから作られ、尾根と谷が削り出されています。

### 森の上

ここから見ると、ほとんどの木は数ピクセルの高さしかありません。それらはカードで、それぞれの木の256枚の画像のうち、近い3枚を表示します。負荷を下げるほかのスイッチは*Try it*にあります。

## 試してみる

- **Virtual geometry**は、幹や岩を画面上の大きさに合ったクラスターで描きます。
- **Level of detail**はピクセル単位の誤差です。4にすると節約されているのが見え、1では見えないはずです。
- 表示の**Triangles**は、実際に描かれているものを示します。

木の画像は、エディターでシーンを初めて開いたときに撮影されます。木の種類ごとに少し時間がかかりますが、その間もエディターは使えます。比べるには、木を選び、*詳細レベル (LOD)* の*遠景カード*をオフにしてください。

## クレジット

- モミの木: LOLIPOPの[Realistic fir trees pack](https://sketchfab.com/3d-models/realistic-fir-trees-pack-lods-gameready-f58e8b6d733e4b0586e5b7db847b89e7)、[CC BY 4.0](https://creativecommons.org/licenses/by/4.0/)。
- そのほかの植物と岩: `../Shared/Vegetation/Island/ATTRIBUTION.txt`。
- 地面: Rob Tuytelの[Forest Ground 01](https://polyhaven.com/a/forrest_ground_01)、Poly Haven、CC0。
- ハイトマップ: `Assets/Textures/Tanegashima_Mountain_Height.attribution.txt`。山は架空のもので、本物の島はもっと平らです。
- Toni Macaroniの[森](https://youtu.be/uR5EvBWxN14)を参考にしました。
