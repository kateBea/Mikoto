# OpenPBR ツアー

Mikotoのただ1つのマテリアルモデル、OpenPBR Surfaceの全パラメーターを1行ずつ並べました。各行は左から右へ自分のパラメーターを変え、ほかは仕様の既定値のままなので、その1つが何をするのかが分かります。

Playを押して、4枚のパネルに沿って飛んでください。

## ステーション

### ベースとスペキュラー

Base_metalness(銅)、specular_roughness、base_diffuse_roughness(EON)、黒いベースの上のspecular_ior、specular_weight、金属でのspecular_color(OpenPBRのF82エッジティント)。

### 異方性とコート

Specular_roughness_anisotropy、coat_weight、金属の上のcoat_roughness、coat_color、coat_darkening、coat_ior。

### ファズ、透過、そのほか

Fuzz_weight、fuzz_roughness、transmission_weight、transmission_depth、subsurface_weight、thin_film_thickness。

### 発光と分散

nit単位のEmission_luminance(10,000 nitが1にあたります)と、スペクトルのパストレーシングでだけ見えるdispersion_scaleです。

## 使いみち

レンダラーを比べるのに使えます。ラスターは同じエネルギーの表でパストレーサーのBSDFを近似するので、どちらでも同じように見えるはずです。Rendering > Reference Rendersで基準画像を保存し、違いをFLIPで測れます。

どれも普通のOpenPBRマテリアルです。マテリアルエディターで開くと、変えているパラメーターが分かります。

## 出典

[OpenPBR Surfaceの仕様](https://academysoftwarefoundation.github.io/OpenPBR/)、[Adobe openpbr-bsdf](https://github.com/adobe/openpbr-bsdf)。
