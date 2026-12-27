# 車両のテストコース

電気ハイパーカーと、スラロームからループまで9つのテスト場所です。

Playを押してWASDで運転してください。1〜9のキー、またはPage UpとPage Downで、各場所のスタートに移れます。

## ステーション

### 中央

すべての道が集まる場所です。乗り上げられる台があります。

### スラローム

一列に並んだポールです。毎回速度を上げて、ハンドルより先にタイヤが負けるところまで試してください。

### 丘

長い波です。速度を出すと、頂上のたびに車が軽くなります。

### ループ

速く入って、アクセルを踏み続けてください。遅すぎると、登る途中で車輪が路面を離れます。

### サーキット

傾斜のついたカーブのある高速コースです。傾きのおかげで、ブレーキなしで抜けられます。

### らせん

回りながら登っていく道です。

### トンネル

橋の下を通って、また外へ出ます。

### リズム

洗濯板のような路面とジャンプが続きます。車輪が頂点だけに触れる速度を見つけてください。

### 高架橋

コース全体を渡る橋です。

## 仕組み

車は**車両**と4つの**車輪**を持つ剛体です。運転中に選んで車両セクションを開くと、エンジンのカーブ、ギア、ブレーキ、ばね、タイヤのグリップをその場で変えられます。`ProvingGround.cs`はキーを読み、カメラを動かし、メーターの針を回し、モーターとタイヤの音を混ぜます。

## クレジット

- 車: vecarz / heynicの[Rimac Nevera R 2025](https://sketchfab.com/3d-models/rimac-nevera-r-2025-wwwvecarzcom-d408d2db07f7432c9e7538406298e712)、[CC BY-NC-SA 4.0](https://creativecommons.org/licenses/by-nc-sa/4.0/)。商用利用はできません。車輪はトレッド、サイドウォール、リムに分けてあります。
- モーター: YCbCrの[Generator loop](https://opengameart.org/content/generator-loop)、CC0。
- タイヤ: Tom Haighの[Car tire squeal](https://opengameart.org/content/car-tire-squeal-skid-loop)、ループ化はqubodup、[CC BY 3.0](https://creativecommons.org/licenses/by/3.0/)。
- フォント: Rajdhani、SIL Open Font License。
- Lewaの[車両物理](https://www.youtube.com/watch?v=QNQDtLFVQMY)を参考にしました。

詳しくは`Assets/ASSET-NOTICES.txt`にあります。
