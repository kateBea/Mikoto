# 肌

同じ頭が2つあります。左は普通の表面、右は光が肌に入って別の場所から出てきます。

Playを押して飛んでください。シーンはパストレーシングで描かれ、カメラが止まっている間にきれいになります。

## ステーション

### 並べて見る

モデルもマップもランプも同じです。右側では影の縁がやわらかく、赤くなります。

### 普通の表面

光は当たった場所で跳ね返ります。鼻や耳は、色を塗った石膏のように見えます。

### 肌

肌の下では赤い光がいちばん遠くまで進み、青い光はほとんど進みません。後ろの暖かいランプを背にして、耳と鼻の横を見てください。

## エディターで試す

右の頭のマテリアルを開いてください。*サブサーフェス*に重み、色、色ごとの半径があります。

## クレジット

頭: Lee Perry-Smithの[Infinite, 3D Head Scan](https://ir-ltd.net/)、[CC BY 3.0](https://creativecommons.org/licenses/by/3.0/)。

## 出典

光の輸送は[PBRT: BSSRDF](https://github.com/mmp/pbrt-v4/blob/master/src/pbrt/bssrdf.h)に、測定された肌の値は[媒質の表](https://github.com/mmp/pbrt-v4/blob/master/src/pbrt/media.cpp)にあります。
