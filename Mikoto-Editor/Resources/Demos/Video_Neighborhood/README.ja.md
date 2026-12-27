# 動画の街

家、アパート、野外映画館のある小さな町です。11の画面が、それぞれの音とともに動画を流し、周りを照らします。

Playを押してWASDで歩いてください。**I**で、段に足を合わせる機能のオンとオフが切り替わります。

## ステーション

### 1軒目の家

2つの階に5つの画面があります。1階には観客のいるプロジェクターと居間のテレビ、台所に1台、2階に机が2つです。中に入ると、近づくにつれて音が大きくなります。

### 2軒目の家

とても大きなテレビが1台あります。横のライトが今流れている映像を読み取るので、床と壁がその色に染まります。

### 3軒目の家

プロジェクターと曲面スクリーンのある、自宅の映画館です。

### アパート

家具付きの部屋が2つずつある2つの建物に、外階段と、1階のラウンジのテレビがあります。

### 野外映画館

大きなスクリーンの前にベンチが並びます。メニューの画質を*Low*と*Ultra*にして、舗装に映る反射を比べてください。

### 屋外広告

通りの上の広告で、昼間でも歩道を照らすほど明るく光ります。

## 仕組み

- 画面は、動画で光るマテリアルを持つメッシュです。横の長方形ライトは画面を**発光元**にしているので、映像の色で照らします。*マテリアルの発光*をオフにすると1色になります。
- 10人が3つの道を歩き、画面の前で立ち止まり、互いをよけます。道の点は`VideoTownRoutes.cs`に、道と速さは各人のインスペクターにあります。
- 6つの庭で、1つのエフェクト`Assets/Particles/Falling leaves.mktpart`から葉が落ちます。
- 光沢のある床には、**確率的スクリーンスペース反射**( レンダラーパネル )で画面が映ります。

## クレジット

- Paolo Mercoglianoの[Low Poly House Interior](https://sketchfab.com/3d-models/low-poly-house-interior-62b1714ef66f4e0d9f42dcd12efb3f52)、[CC BY 4.0](http://creativecommons.org/licenses/by/4.0/)
- Katydidの[Modern apartment interior](https://sketchfab.com/3d-models/modern-apartment-interior-400c9069181a4342a7142433dfa3466e)、CC BY 4.0
- assetfactoryの[Generic white digital Projector](https://sketchfab.com/3d-models/generic-white-digital-projector-0a314ba660ee405db0df4e0c422fcd12)、[Sketchfab Standard](https://sketchfab.com/licenses)
- Sousinhoの[Basic PC Monitors](https://sketchfab.com/3d-models/basic-pc-monitors-58a2dba70e4f4752962ee98a9d6827be)、CC BY 4.0
- ItsRobinの[Retro TV](https://sketchfab.com/3d-models/retro-tv-6805b862171343cba7ba261ff10579f9)、CC BY 4.0
- CN Entertainmentの[TV](https://sketchfab.com/3d-models/tv-1b7eff20a86b4cc692bc4222ac1ac252)、CC BY 4.0
- nitwit.friendsの[Xbot multiple animations](https://sketchfab.com/3d-models/xbot-multiple-animations-d96647512d9249b083d70e383944bdbf)、CC BY 4.0
- Klessの[Scanned Plants and Grass](https://sketchfab.com/3d-models/scanned-plants-and-grass-free-download-d0fbc8fecfbb40bf9029bc97b6e9e122)、CC BY 4.0
- iGauravRajputの[Realistic Vine plants](https://sketchfab.com/3d-models/realistic-vine-plants-3d-model-free-d7a591201b904a66a114ebb9347bc6b8)、CC BY 4.0
- YouniqueĪdeaStudioの[Lemon Leaf](https://sketchfab.com/3d-models/lemon-leaf-0ecdce2705c649638c7d4d791899e1bd)、CC BY 4.0
- 空: Farm Field, pure sky、Poly Haven、CC0。フォント: JetBrains Mono、SIL Open Font License。
- れんがと草: `Assets/Textures/Brick_Credits.txt`と`Grass_Credits.txt`。録画はプロジェクトの所有者が提供しました。
- 反射は[Frostbite, Stochastic Screen-Space Reflections](https://advances.realtimerendering.com/s2015/Stochastic%20Screen-Space%20Reflections.pptx)と[AMD FidelityFX SSSR](https://github.com/GPUOpen-Effects/FidelityFX-SSSR)を参考にしました。
