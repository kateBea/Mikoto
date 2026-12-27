# MaterialXガイド

MikotoのMaterialX対応をひと通り見ていきます。`.mtlx`ドキュメントのインポート、MaterialXのサーフェスモデルとノードがMikotoのマテリアルになる仕組み、色空間、テクスチャ、バリアント、MaterialXへの書き戻しです。

## MaterialXとは

[MaterialX](https://materialx.org)は、マテリアルをノードグラフとして記述するためのオープンな標準です。Academy Software Foundationが管理し、Blender、Houdini、Maya、Unreal、USDのツールで使われています。`.mtlx`ドキュメントには、ノードグラフ( テクスチャ、計算、ノイズ )、サーフェスシェーダー( Standard Surface、[OpenPBR](https://academysoftwarefoundation.github.io/OpenPBR/)、glTF PBR、UsdPreviewSurface )、それらを使うマテリアルが入っています。

MikotoはMaterialXのシェーダーを動かすのではなく、ドキュメントを自分のマテリアルグラフに翻訳します。結果はふつうのMikotoマテリアルなので、ラスターでも、パストレーサーでも、互換レンダラーでも動き、グラフもほかのマテリアルと同じように開いて編集できます。

## はじめに

### MikotoのMaterialX

プロジェクトは`Scene/Start.mktscn`で開き、これらの手順ごとに看板があります。

### インポート

コンテンツブラウザーで`Assets/MaterialX`を開きます。
- `.mtlx`のカードをダブルクリックすると、そのドキュメントをインポートします。
- または、空いているところを右クリックして**MaterialX ドキュメントを検証**を選ぶと、フォルダーのドキュメントをまとめてインポートします。

インポートは裏で進み、ステータスバーに進み具合が出ます。MaterialXのマテリアルは、`.mtlx`の隣の`<document>_<material>.mktmtl`になり、`.mtlx`のカードには最初のマテリアルのサムネイルが出ます。新しいファイルがまだ見えなければ、右クリック › 更新を選んでください。

### ステーションを回る

`Scene/Validation.mktscn`をダブルクリックします( 手順1のマテリアルが必要です )。歩いていくと、ガイドがステーションごとに説明します。レンダラー › パストレーシングをオンにすると、同じマテリアルをパストレーシングで見られます。インポートした`.mktmtl`をダブルクリックするとグラフが開きます。インポートのログ( コンソール )には、近似したものがすべて並びます。

### エクスポートと再インポート

インポートした`.mktmtl`を右クリックして**MaterialX にエクスポート**を選ぶと、`.mtlx`として書き戻します。そのファイルの色をテキストエディターで変えると、コンテンツブラウザーがもう一度インポートします。

Playを押してWASDで歩いてください。

## インポートの仕組み

- **サーフェスシェーダー**( Standard Surface、OpenPBR、glTF PBR、UsdPreviewSurface、Disney Principled )は、MikotoのPrincipledノードに対応します。コート、シーン( OpenPBRのfuzz )、透過、サブサーフェス、薄膜、スペキュラー、OpenPBRのそのほかのローブは、マテリアル自身のプロパティになります。下の*ローブとレイヤー*を見てください。
- **シェーディングモデルはマテリアルに1つです**。ドキュメントが複数を求めるときは、透過がサブサーフェスより、サブサーフェスがコートより優先され、外したレイヤーはインポートのログに出ます。Mikotoにローブのない入力( コート自身の異方性や法線など )は、ドキュメントで設定されていればログに出ます。
- **パターンノード**は、Mikotoのノードライブラリに対応します( 計算、ベクトル、ミックス、条件、テクスチャ、ジオメトリ )。ノイズのノードは、MaterialX自身のノイズをMikotoに移植したものになるので、ほかのMaterialXレンダラーと模様が一致します。
- **ノード定義**がドキュメントに書かれていれば、マテリアル関数になります( `<document>_<node>.mfunc` )。ノードグラフで実装されたライブラリのノード( `place2d`、`checkerboard`、`ramp4`、glTFの画像ノードなど )は、ドキュメントの隣の`MaterialX_Library/`に、型付きの定義ごとに1ファイルの共有関数になり( `ND_ramp4_color3.mfunc` )、インポートしたグラフが読みやすく保たれます。関数で扱えないピン( 文字列 )を持つ定義は、マテリアルの中に展開します。ライブラリがシェーダー言語でだけ実装している`hsvtorgb`、`rgbtohsv`、`ramplr`、`ramptb`は、Mikoto自身のノード( HSV to RGB、RGB to HSV、Lerp )になります。`hextiledimage`は、ふつうの繰り返し画像として読みます。
- **ジオメトリの空間:** `position`と`normal`は、`space`入力に従います。オブジェクト空間( MaterialXの既定 )はMikotoのObject PositionとObject Normalを読むので、3Dノイズは動く物体に貼り付いたままです。`model`空間はオブジェクト空間として、オブジェクト空間の接線はワールド空間として読みます。
- **固定の設定**( フラクタルのオクターブ数、Worleyのスタイル、`extract`のインデックス )は、定数ノードやグラフの入力をたどって求めます。グラフが計算する値だけは既定に戻り、ログに出ます。
- **色空間**は、MikotoのリニアRec.709に変換します。sRGB、ガンマ2.2/1.8/2.4のRec.709、ACEScg、AP1、Adobe RGB、Display P3です。sRGBのカラー画像はサンプラーのデコードを使い、ほかのカーブと原色はグラフに加えます。
- **パラメーターとバリアント:** ノードグラフの入力と、バリアントが変える入力は、マテリアルパラメーターになります。バリアントはそれぞれマテリアルインスタンス`<document>_<material>_<variant set>_<variant>.mktmtl`になります。
- **単位:** OpenPBRの発光はニト( 1000ニト = 強さ1 )、薄膜の厚さはマイクロメートル( ナノメートルに変換 )です。

## ローブとレイヤー

Mikotoのマテリアルモデルは[OpenPBR](https://academysoftwarefoundation.github.io/OpenPBR/)に沿っています。次のローブはラスターとパストレーサーの両方で描かれ、マテリアルのインスペクターの**ローブ**に出ます。

- **拡散ラフネス**( `base_diffuse_roughness`、Standard Surfaceの`diffuse_roughness` ): エネルギーを保つOren–Nayarモデル、[EON](https://jcgt.org/published/0014/01/06/)です( Portsmouth, Kutz and Hill、2025 )。0はランバートで、1ではエネルギーを失わずに、粘土や漆喰のような平らで粉っぽい見た目になります。
- **スペキュラーの異方性**( `specular_roughness_anisotropy`、Standard Surfaceの`specular_anisotropy`と`specular_rotation`、glTFの`anisotropy_strength`と`anisotropy_rotation` ): ハイライトが、最初のUVセットの接線を回転させた向きに伸びます。glTFの強さは、マテリアルの粗さでの2つの粗さの比に合わせます。
- **コートの色、IOR、暗さ**: コートは下にあるものに色を付け、自分の屈折率で反射し( OpenPBRの既定は1.6 )、閉じ込めた光の分だけ下を暗くします( `coat_darkening`。OpenPBRでは1、glTFのクリアコートでは0 )。
- **透過ボリューム**( `transmission_depth`、`transmission_color`、`transmission_scatter`とその異方性 ): 色は、内部をその深さだけ進んだあとに残る光で、内部では散乱も起きます。深さが0なら、色は表面の色付けになります。パストレーサーはボリュームを追跡し、ラスターは吸収の分だけ色を付けます。
- **分散**( OpenPBRのアッベ数とスケール、Standard Surfaceの`transmission_dispersion`、glTFの`dispersion` ): スペクトルのパストレーサーが、光を波長ごとに分けます( アッベ数からコーシーの式で )。ラスターとRGBのパストレーシングでは無視します。
- **サブサーフェスの半径**( `subsurface_radius`とそのスケール ): チャンネルごとの平均自由行程( シーンの単位 )で、`subsurface_color`がボリュームのアルベドです( van de Hulstの逆算 )。
- **薄壁**: ガラスは薄い殻になります。薄壁のサブサーフェスには、Mikotoでは拡散透過がなく、中身の詰まったボリュームとして散乱し、ログにもそう出ます。
- **グラフで動かすレイヤー:** コート、透過、シーン( fuzz )、薄膜の重みは、ノードグラフから取れます。PrincipledノードのCoat Weight、Transmission、Sheen Weight、Thin Film Weightのピンに入り、ピクセルごとに変わります。色、粗さ、IOR、厚さはマテリアルのプロパティのままです。バリアントもこれらの重みを変えられます。
- **Disney Principled**は、モデルが一致するところ( スペキュラーの量、異方性の伸び、4分の1の強さのコート )では正確に対応します。シーンと拡散サブサーフェスは近似で、ログに出ます。

## 画像ノード

画像のサンプルは、ドキュメントの`uaddressmode`と`vaddressmode`( periodic、clamp、mirror、constant )、`filtertype`を保ちます。clampとmirrorは縁から半テクセル内側にとどまり、constantは画像の外で黒を読みます( ノードの`default`値ではなく、それはログに出ます )。closestは1テクセルを読み、cubicは線形として読みます。Sample Textureノードにも同じ設定が出ます。

## エクスポート

`.mktmtl`を右クリック › **MaterialX にエクスポート (OpenPBR)** で、グラフの付いたOpenPBRサーフェスとして、隣に`<material>.mtlx`を書き出します。**MaterialX にエクスポート (Standard Surface)** なら、AutodeskのStandard Surfaceになります。OpenPBRは上のローブをすべて運べます。Standard Surfaceにはコートの暗さがなく、異方性は角度で回すので、運べないものはログに並びます。グラフが呼ぶマテリアル関数は、MaterialXのノード定義として同じドキュメントに書くので、ステーション8の縞模様は往復しても残ります。

- **ボリューム:** ガラスの減衰色、距離、散乱は、`transmission_color`、`transmission_depth`、`transmission_scatter`として書き出します。ボリュームがなければ、Mikotoのガラスに色を付けるベースカラーが、透過の色になります。サブサーフェスは、平均自由行程を半径とスケールとして書き出します。
- **アルファマスク:** MaterialXにはカットオフがないので、マスクのマテリアルは、不透明度を`ifgreatereq( alpha, cutoff, 1, 0 )`として書きます。インポーターはこの形を見分けて、マスクとして読み戻します。
- **レイヤーの重み**がグラフで動くときは、重みのグラフ入力として書き出します。

**MaterialX ドキュメントを検証**は、フォルダー全体を往復させます。すべての`.mtlx`をインポートし、結果を`materialx-validation/`へ書き出し、書き出したドキュメントをMaterialXのライブラリで確かめ、近似したものをすべて`materialx-validation.txt`に書きます。往復の結果を見るには、`materialx-validation/`の中でもう一度実行してから、`Scene/Round_Trip.mktscn`を開いてください。台座の下がインポートした球、上が往復した球です。

## 今の制限

- シェーディングモデルはマテリアルに1つです。透過、サブサーフェス、コートは重ねられません。
- グラフを受けるのはレイヤーの重みだけです。コートの色、膜の厚さ、ボリュームの深さがグラフから来るときは、既定値のままです( ログに出ます )。
- コートの異方性と法線はなく、薄壁のサブサーフェスは中身の詰まったボリュームです。異方性は最初のUVセットの接線に従うので、OpenPBRの`geometry_tangent`はログに出ます。
- 髪( Chiang )とunlitのサーフェスシェーダーはインポートしません。それらのマテリアルはPrincipledの既定値のままです( ログに出ます )。
- 書き出せるのはサーフェスマテリアルだけです。ボリュームシェーダー( `volumematerial` )に当たるものは、Mikotoにありません。

## 実際のドキュメントで試す

`Assets/MaterialX_External`には、**MaterialX ドキュメントを検証**のための実際のデータがあります。physicallybased.infoの測定された122のマテリアル( OpenPBR )、MaterialX自身の例のドキュメント、[AMDのMaterialXライブラリ](https://matlib.gpuopen.com)のパッケージ用の`GPUOpen`フォルダーです。どれかのフォルダーの空いているところを右クリックし、**MaterialX ドキュメントを検証**を選んでください。レポート`materialx-validation.txt`に、近似したものがすべて並びます。それぞれの出どころはそこのREADMEにあります。

## ステーション

### サーフェスモデル

( `Surface_Models.mtlx` )

MaterialXは、いくつものシェーディングモデルで表面を記述します。MikotoはStandard Surface、OpenPBR、glTF PBR、UsdPreviewSurface、Disney Principledを自分のPrincipledノードにインポートするので、ファイルがどのモデルでも同じ見た目になります。列に沿って比べてください。

**Standard Surface**

- **Standard Surface red plastic**: 光沢のある赤。
- **Standard Surface gold**: 金の金属。
- **Standard Surface glass**: 透明なガラス( 誘電体 )。
- **Standard Surface car paint**: くっきりしたクリアコートの下の濃い青。

**OpenPBR**

- **OpenPBR red plastic**: 同じ列のStandard Surfaceの球と同じ見た目です。
- **OpenPBR gold**: 同じ列のStandard Surfaceの球と同じ見た目です。
- **OpenPBR glass**: 同じ列のStandard Surfaceの球と同じ見た目です。
- **OpenPBR car paint**: 同じ列のStandard Surfaceの球と同じ見た目です。

**glTF PBR**

- **glTF PBR red plastic**: 同じ列のStandard Surfaceの球と同じ見た目です。
- **glTF PBR gold**: 同じ列のStandard Surfaceの球と同じ見た目です。
- **glTF PBR glass**: 同じ列のStandard Surfaceの球と同じ見た目です。
- **glTF PBR car paint**: 同じ列のStandard Surfaceの球と同じ見た目です。

**UsdPreviewSurface**

- **UsdPreviewSurface red plastic**: 同じ列のStandard Surfaceの球と同じ見た目です。
- **UsdPreviewSurface gold**: 同じ列のStandard Surfaceの球と同じ見た目です。
- **UsdPreviewSurface glass ( opacity )**: UsdPreviewSurfaceには透過がないので、アルファブレンドの球です。
- **UsdPreviewSurface car paint**: 同じ列のStandard Surfaceの球と同じ見た目です。

**Disney Principled**

- **Disney Principled red plastic**: 同じ列のStandard Surfaceの球と同じ見た目です。
- **Disney Principled gold**: 同じ列のStandard Surfaceの球と同じ見た目です。
- **Disney Principled glass**: 同じ列のStandard Surfaceの球と同じ見た目です。
- **Disney Principled car paint**: 同じ列よりコートが弱めです。Disneyのクリアコートは4分の1の強さです。

### OpenPBRのローブ

( `OpenPBR_Lobes.mtlx` )

OpenPBRは、表面をレイヤー( ローブ )で組み立てます。2列目には、粗い拡散、異方性、コートの色とIORと暗さ、ボリューム、分散、サブサーフェスの半径という、そのほかのローブがあります。ラベルに書かれた球と比べてください。

**基本のローブ**

- **Plain base ( reference )**: 灰色の粗い誘電体。
- **Metal**: 磨いた金。
- **Transmission**: 緑がかったガラス。
- **Subsurface**: ろうのようにやわらかい肌の色。
- **Coat**: 光沢のあるコートの下の赤。
- **Fuzz ( sheen )**: ベルベット。濃い赤の縁がやわらかく光ります。
- **Thin film 0.5 um**: 暗い下地にシャボン玉の色。
- **Emission 1000 nits**: 強さ1でオレンジに光ります。

**そのほかのローブ**

- **Diffuse roughness 1 vs Plain**: Plainより平らで粉っぽくなります。粗い拡散( EON )では、太陽側の縁が明るく、明暗の境目が暗くなります。
- **Anisotropy 0.9 vs Metal**: Metalの丸いハイライトが、UVの向きに伸びます。
- **Blue coat color vs Coat**: 青いコート越しに見た白です。コートは下にあるものに色を付けます。
- **Coat IOR 2.5 vs Coat**: Coatよりコートの反射が明るく、下の赤が暗くなります( コートの暗さ )。
- **Transmission depth + scatter vs Glass**: パストレーサーでは、厚いところが緑で乳白色、薄い縁は澄んで見えます。ラスターでは色が付くだけです。
- **Dispersion vs Glass**: スペクトルのパストレーサーでは、縁に虹色の帯が出ます。ラスターとRGBのパストレーシングでは、ふつうのガラスです。
- **Subsurface radius red vs Subsurface**: パストレーサーでは、赤い光がSubsurfaceより遠くまでにじみ、緑と青は表面の近くにとどまります。
- **Thin walled vs Subsurface**: Subsurfaceと同じく中身が詰まっています。Mikotoには薄い殻の拡散透過がありません( ログに出ます )。
- **Coat IOR 2.5, darkening 0**: Coat IOR 2.5と同じコートで、下地はCoatと同じ明るさです。暗くする効果がオフです。

### シェーディングモデルはマテリアルに1つ

( `Shading_Models.mtlx` )

Mikotoのマテリアルには、シェーディングモデルが1つだけあります。ファイルが複数を求めるときは、透過がサブサーフェスより、サブサーフェスがコートより優先されます。シーンはどのモデルとも組み合わせられます。

- **Coat only ( reference )**: 光沢のあるコートの下の赤。
- **Subsurface + coat**: サブサーフェスが優先です。コートは描かれず、ログに名前が出ます。
- **Transmission + subsurface + coat**: 透過が優先で、ふつうのガラスになります。外したサブサーフェスとコートはログに出ます。
- **Transmission + sheen**: 縁がピンクに光るガラスです。シーンはどのモデルとも組み合わせられます。

### グラフで動かすローブ

( `Graph_Lobes.mtlx` )

コート、透過、シーン、薄膜がどれだけあるかは、Principledの重みのピンを通してグラフで決められます。色、粗さ、IOR、厚さはマテリアルのプロパティのままなので、グラフから来る厚さはログに出て、一定のままです。

- **Coat = 1 ( reference )**: 光沢のあるコート。
- **Coat from noise**: コートが、やわらかいまだらになって出たり消えたりします。
- **Transmission from noise**: まだらのガラスで、間は不透明な白です。
- **Sheen from noise**: ピンクの縁の光が、まだらにだけ出ます。
- **Thin film thickness from noise**: シャボン玉の色が1色だけです。厚さはまだ一定で( ログに出ます )、グラフを受けるのは重みだけです。
- **Thin film weight from noise**: 暗い下地に、シャボン玉の色がまだらに出ます。
- **Base color from noise**: 赤と黄のまだらです。ベースカラー、粗さ、メタリック、発光、法線にはグラフが使えます。

### 色空間

( `Color_Spaces.mtlx` )

色は、インポートのときに元の色空間からMikotoのリニアRec.709へ変換します。Authored: 1つのオレンジをそれぞれの色空間で書いたもの。Reference: 同じオレンジをlin_rec709で書いたもの。No conversion: 書かれた数値をそのままリニアとして読んだもの。知らない色空間はそのままにして、ログに出します。

**Authored**

- **srgb_texture**: 真ん中の列と同じオレンジ。インポート時に変換されます。
- **g22_rec709**: 真ん中の列と同じオレンジ。インポート時に変換されます。
- **rec709_display**: 真ん中の列と同じオレンジ。インポート時に変換されます。
- **acescg**: 真ん中の列と同じオレンジ。インポート時に変換されます。
- **g22_ap1**: 真ん中の列と同じオレンジ。インポート時に変換されます。
- **adobergb**: 真ん中の列と同じオレンジ。インポート時に変換されます。
- **lin_displayp3**: 真ん中の列と同じオレンジ。インポート時に変換されます。
- **srgb_displayp3**: 真ん中の列と同じオレンジ。インポート時に変換されます。
- **srgb_texture from its node graph**: 同じオレンジ。定数がノードグラフの色空間を引き継ぎます。
- **studio_log ( unknown )**: 知らない色空間はそのままです( ログに出ます )。No conversionの球と同じになります。

**Reference**

- **lin_rec709 reference**: 基準のオレンジ。lin_rec709で書いてあります。
- **lin_rec709 reference**: 基準のオレンジ。lin_rec709で書いてあります。
- **lin_rec709 reference**: 基準のオレンジ。lin_rec709で書いてあります。
- **lin_rec709 reference**: 基準のオレンジ。lin_rec709で書いてあります。
- **lin_rec709 reference**: 基準のオレンジ。lin_rec709で書いてあります。
- **lin_rec709 reference**: 基準のオレンジ。lin_rec709で書いてあります。
- **lin_rec709 reference**: 基準のオレンジ。lin_rec709で書いてあります。
- **lin_rec709 reference**: 基準のオレンジ。lin_rec709で書いてあります。
- **lin_rec709 reference**: 基準のオレンジ。lin_rec709で書いてあります。

**No conversion**

- **no conversion**: 同じ数値を変換しないもの。色空間を無視するとこうなります。
- **no conversion**: 同じ数値を変換しないもの。色空間を無視するとこうなります。
- **no conversion**: 同じ数値を変換しないもの。色空間を無視するとこうなります。
- **no conversion**: 同じ数値を変換しないもの。色空間を無視するとこうなります。
- **no conversion**: 同じ数値を変換しないもの。色空間を無視するとこうなります。
- **no conversion**: 同じ数値を変換しないもの。色空間を無視するとこうなります。
- **no conversion**: 同じ数値を変換しないもの。色空間を無視するとこうなります。
- **no conversion**: 同じ数値を変換しないもの。色空間を無視するとこうなります。
- **no conversion**: 同じ数値を変換しないもの。
- **no conversion**: 同じ数値を変換しないもの。

### 画像

( `Images.mtlx` )

画像ノードはテクスチャのサンプルになります。カラー画像は色空間から変換し、データ画像はリニアで読みます。サンプルは、アドレスモード( periodic、clamp、mirror、constant )とclosestフィルターを保ちます。

**カラー画像**

- **srgb_texture ( reference )**: 描いたとおりのチャート。灰色の段階と鮮やかな色です。
- **raw**: 明るく色あせて見えます。rawはファイルをリニアのデータとして読みます。
- **g22_rec709**: srgb_textureとほとんど同じ。グラフに2.2のカーブがあります。
- **adobergb**: 色がより鮮やかです。Adobe RGBは原色の範囲が広いためです。

**ほかの画像**

- **3x tiling, clamp address**: 隅にチャートが1つあり、縁のテクセルが残りに引き伸ばされます。
- **3x tiling, mirror address**: 3x3に繰り返し、1つおきに反転するので、継ぎ目が出ません。
- **3x tiling, constant address**: 隅にチャートが1つ、ほかは黒です。
- **40x tiling, closest filter**: くっきりしたピクセル状の色です。1回のサンプルで1テクセルを読みます。
- **Roughness image**: くっきりとぼやけの縞が交互に並ぶ金。
- **Normal map**: 丸いでこぼこの格子。太陽の側から照らされます。
- **camera_log ( unknown )**: rawと同じくリニアのデータとして読みます。知らない色空間はログに出ます。

### ノイズノード

( `Noise.mtlx` )

MaterialXのノイズノードは、MaterialX自身のノイズをMikotoに移植したものになるので、ほかのMaterialXレンダラーと模様が一致します。オクターブ数は、定数やグラフの入力から来るなら求められ、計算されるときだけ3として読みます。

- **noise2d ( UV x 8 )**: UVに沿ったやわらかい模様。
- **noise3d**: 球全体で途切れない、やわらかい3Dの模様。
- **fractal3d 5 octaves**: 細かい、雲のような模様。
- **cellnoise3d**: 縁のはっきりした単色のブロック。セルごとに1つのランダムな値です。
- **worleynoise3d distance**: いちばん近いセルの点までの距離。中心が暗く、境目が明るくなります。
- **worleynoise3d solid**: 形のそろわない単色のセル。
- **fractal3d, octaves from a graph input**: 5オクターブの球と同じか、それ以上に細かい模様です。数の7は、グラフの'detail'入力から求めます。

### ノード定義

( `Functions.mtlx` )

ファイルが定義するノード( stripes )は、マテリアル関数Functions_stripes.mfuncになります。グラフを持つライブラリのノード( checkerboard、ramp4 )は、MaterialX_Library/の共有関数になります。hsvtorgb、rgbtohsv、ramplr、ramptbは、Mikoto自身のノードになります。

- **stripes ( own definition )**: 赤と白の帯。マテリアルを開くと、グラフがFunctions_stripes.mfuncを呼んでいます。
- **stripes again, other inputs**: 同じ関数に別の入力を渡した、細い青と黄の帯。
- **checkerboard ( library )**: UVの市松模様。グラフはMaterialX_Library/ND_checkerboard_color3.mfuncを呼びます。フォルダーのすべてのドキュメントが共有する関数です。
- **ramp4 ( library )**: UVの四隅の色のグラデーション。MaterialX_Library/ND_ramp4_color3.mfuncです。
- **hsvtorgb ( native node )**: 明るい青( 色相0.6、彩度0.8、明度0.9 )。MikotoのHSV to RGBノードです。
- **ramplr ( native nodes )**: Uに沿ってオレンジから青へ。範囲を区切ったU座標のlerpです。
- **surface_unlit ( unsupported )**: 白っぽい灰色。surface_unlitには対応していないので、マテリアルは既定値のままです( ログに出ます )。

### バリアントとパラメーター

( `Variants.mtlx` )

ノードグラフの入力と、バリアントが変える入力は、マテリアルパラメーターになります。'Finish'のバリアントは、それぞれPaintのマテリアルインスタンスです。球を選んで、インスペクターでパラメーターを見てください。

- **Paint ( parent )**: 斑点のある赤。パラメーター( tint、grain、specular_roughness )がインスペクターに出ます。
- **Finish: Cobalt**: 斑点のある青。tintを上書きしたPaintのインスタンスです。
- **Finish: Rough**: つやのない、斑点の細かい赤。粗さとgrainを上書きしています。
- **Finish: Lacquered**: 光沢のあるコートの下の、斑点のある緑。コートはレイヤーの重みなので、バリアントでオンにできます。

### 単位とアルファ

( `Units_and_Alpha.mtlx` )

OpenPBRは発光をニト、薄膜をマイクロメートルで測ります。Mikotoが両方を変換するので、どの組も一致します。glTFのアルファモードと不透明度は、マスクかブレンドのマテリアルになります。

**単位**

- **Standard Surface emission 1**: オレンジに光ります。
- **OpenPBR 1000 nits**: 左隣と同じ明るさ。1000ニトは強さ1です。
- **Standard Surface thin film 500 nm**: シャボン玉の色。
- **OpenPBR thin film 0.5 um**: 左隣と同じ色。0.5 umは500 nmです。

**アルファ**

- **glTF alpha mask**: 縁のはっきりした丸い穴。カットオフ0.5のアルファマスクです。書き出すとifgreatereq( alpha, 0.5, 1, 0 )になり、またマスクとして読み込まれます。
- **glTF alpha blend 0.4**: 半透明の青。
- **Standard Surface opacity 0.5**: 半分透けたオレンジ( ブレンド )。
- **USD specular workflow**: 白いハイライトの緑のプラスチック。スペキュラーのワークフローは、メタリックと粗さとして読みます( ログに出ます )。

### 再インポート

( `Reimport_Test.mtlx` )

Reimport_Test.mtlxをテキストエディターで開き、base_colorを変えて保存してください。コンテンツブラウザーが気づいてもう一度インポートし、見本が新しい色になります。

- **Reimport_Test**: Reimport_Test.mtlxで色を変えて保存すると、球も変わります。

`Assets/MaterialX/textures`のテクスチャ( カラーチャート、粗さの縞、法線のでこぼこ、アルファの切り抜き )は、このプロジェクトのために作りました。
