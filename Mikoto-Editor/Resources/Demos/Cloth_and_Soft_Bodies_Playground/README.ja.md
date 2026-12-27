# 布とソフトボディ

風になびく5枚の旗、4枚のテーブルクロス、球にかけた2枚の布、2つのやわらかいボールです。すべてJoltがシミュレーションします。

Playを押して広場に沿って飛んでください。

## ステーション

### 旗

14メートルのポールに掲げた、6 x 4メートルの旗です。スペイン、日本、フランス、ドイツ、イタリアが並びます。固定されているのはポール側の縫い目だけです。残りは広場の**風のエリア**で動き、突風が旗から旗へと渡っていきます。

### テーブルクロス

アイボリーの綿、青い麻、サンゴ色の正方形、やわらかい青緑の布です。何も留めていません。重さと摩擦だけでテーブルに載っているので、滑り落ちることもあります。

### ドレープ

同じ綿の布が球に2回かぶさり、自分でひだを作ります。

### ソフトボディ

空気の入った2つのボールです。左は空気圧が低くてへたり、右は張っていて弾みます。

## 試してみる

- *Plaza wind*を選び、再生中に突風と向きを変えてみてください。
- 布を選ぶと、重さ、伸び、曲げ、減衰がインスペクターにあります。
- 選んだ布に重なる点は布の頂点です。固定された点は目立って見えます。

布は自分自身とは衝突しません。強い風で押し合わされたひだは、すり抜けることがあります。

## クレジット

- 旗: [Flagpedia](https://flagpedia.net/download/api)、元はWikimedia Commons( [スペイン](https://commons.wikimedia.org/wiki/File:Flag_of_Spain.svg)、[日本](https://commons.wikimedia.org/wiki/File:Flag_of_Japan.svg)、[フランス](https://commons.wikimedia.org/wiki/File:Flag_of_France.svg)、[ドイツ](https://commons.wikimedia.org/wiki/File:Flag_of_Germany.svg)、[イタリア](https://commons.wikimedia.org/wiki/File:Flag_of_Italy.svg) )。
- 布地: Rob Tuytelの[Fabric Pattern 07](https://polyhaven.com/a/fabric_pattern_07)、Poly Haven、CC0。
- Joltの布の作り方: [SoftBodyCreator.cpp](https://github.com/jrouwe/JoltPhysics/blob/master/Samples/Utils/SoftBodyCreator.cpp)。
