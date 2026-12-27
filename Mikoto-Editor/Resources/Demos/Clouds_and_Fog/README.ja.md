# 雲と霧

雲、もや、かすみをパストレーシングで一度に見られます。光は、空気や水滴の中と同じように散乱します。

Playを押して飛んでください。カメラが止まっている間に画像がきれいになります。*Try it*の**Renderer**で、ラスターがどこまで近いか見られます。

## ステーション

### 全体

太陽、積雲の空、地面の上のかすみです。3本の暗い柱が、空気の中に影を落とします。

### 地面のもや

地面で濃く、上へ行くほど薄くなる霧の箱です。柱が中に暗い筋を刻みます。

### グリッドの霧

密度の3Dグリッドから作った霧の球です: `Assets/Volumes/SoftSphere.mktvol`。

### 嵐の雲

後ろの空より濃い、独立した1つの雲です。アクターを動かすと雲もついてきます。

## エディターで試す

- 雲か霧を選んでマテリアルをクリックすると、密度、散乱、吸収があります。複数のボリュームで1つのマテリアルを共有できます。
- 別のボリュームマテリアルを欄にドロップすると入れ替わります。
- 画像が落ち着くように、風は0にしてあります。雲に風を与えると流れていきます。

## 出典

- [PBRT: 媒質](https://pbr-book.org/4ed/Volume_Scattering/Media)、[ボリュームの積分器](https://pbr-book.org/4ed/Light_Transport_II_Volume_Rendering/Volume_Scattering_Integrators)、[位相関数](https://pbr-book.org/4ed/Volume_Scattering/Phase_Functions)
- Alex Tardif、[GPU Tracing Participating Media](https://alextardif.com/ParticipatingMedia.html)
