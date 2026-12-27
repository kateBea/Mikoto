# アニメーションの遊び場

昼のHDRの空と、それに合わせたイメージベースドライティングを使った、1920 x 1080のラスターのデモです。ワールド選択から開き、Playを押して、ゲームビューをクリックしてください。

WASDで、カメラの向きを基準に動きます。フォーカスしたGameの画面上でマウスの右ボタンを押したままドラッグすると視点が回り、ホイールでズームします。Shiftを押しながら動くと走りにクロスフェードし、放すと歩きに戻ります。SpaceでJumpクリップと物理のジャンプ、Iで足のIKの切り替え、Rでプレイヤーのリセットです。

キャラクターは、衝突、段差、斜面、ジャンプにJoltの仮想キャラクターコントローラーを使います。Ozzが、ブレンドしたポーズのあとで2ボーンの拘束をかけます。足のスクリプトは静的な衝突形状を調べ、足を振っている間と空中では拘束を弱めます。足首とかかとの支えをアクターの支えと比べ、地形の差だけを加えるので、平らな地面ではアニメーションは変わりません。でこぼこの地面では、膝は安定した前方のヒントを使い、足は測った向きに従います。低い段に届くための腰の小さなずれは、見た目専用の子アクターが受け持ちます。衝突カプセルは物理に従います。待機、歩き、走りは時間を決めたクリップのクロスフェードです。アニメーショングラフとブレンドスペースを使った例は、キャラクターラボにあります。

ほかの展示では、動く的に結んだリグのゴール(`LookAt`と`RightHand`)、待機から歩き、走りへ自分で移るアニメーショングラフ(`Assets/Animation/Idle Walk Run.mktanimgraph`)、独立した待機と浮遊の再生、複数メッシュのスキニング、手作りのジャンプクリップが見られます。Deadpoolは、インポートした`ymca`の踊りをすべてのスキンメッシュで再生し、Miss Galaxyは、インポートした`walking`を繰り返します。

地面、段、坂は、Surfaceマテリアルの手続き型の市松模様です。マス目の大きさとオフセットはワールド単位なので、拡大した箱でも正方形の大きさはそろいます。地面か階段のマテリアルを開くと、色、マス目の大きさ、オフセット、有効かどうかを変えられます。

デモにあるglTFファイルは、大きさをそろえる親を加え、共有プレハブの元のバッファーとテクスチャを参照しています。元のアセットとライセンスはPrefabsに残っていて、大きなメッシュバッファーはコピーしていません。キャラクターとマテリアルは、デモ共通のSharedフォルダーにあります。このデモを別の場所へ移すときは、Sharedと、エディターのPrefabsとPreviewsフォルダーも一緒に持っていってください。

## ステーション

### 階段と足のIK

段を上り、坂を下りてください。Iで、2ボーンの足のIKのオンとオフが切り替わります。市松模様の大きさは、ワールドの中で一定です。

### でこぼこの地面

低いブロックの上で、足の置き方を比べてください。振っている足は、少しずつ拘束から外れます。

### 視線のIK

リグのLookAtゴールが、青緑の的を追います。その下で、待機のクリップは続いています。

### 2ボーンの到達

リグのRightHandゴールが的を追い、届くように肩と肘が曲がります。

### コントローラーとクロスフェード

待機、歩き、走りが、終了時間による遷移と0.35秒のクロスフェードで入れ替わります。このアニメーターをアニメーショングラフで開いてください。

### インポートした待機と浮遊

独立した2つのアニメーターが1つのモデルを共有し、それぞれ別のインポートしたクリップを再生します。

### 共有スキニング

DeadpoolのYMCAの踊りは、複数のスキンメッシュを動かします。

### 歩きのサイクル

Miss Galaxyは、元のスキンとマテリアルのまま、インポートした歩きのアニメーションを繰り返します。

### 手作りのジャンプ

この展示は、手作りのジャンプクリップを繰り返します。Spaceを押すと、プレイヤーがジャンプの姿勢に移ります。

## アセットのクレジット

- Xbot: {"author":"nitwit.friends (https://sketchfab.com/nitwit.friends)","license":"CC-BY-4.0 (http://creativecommons.org/licenses/by/4.0/)","source":"https://sketchfab.com/3d-models/xbot-multiple-animations-d96647512d9249b083d70e383944bdbf","title":"Xbot multiple animations"}
- Bee: {"author":"Jakob Henerey (https://sketchfab.com/hellonintendo8)","license":"CC-BY-4.0 (http://creativecommons.org/licenses/by/4.0/)","source":"https://sketchfab.com/3d-models/bee-d4683f98637745f1a989bb013215c8de","title":"Bee"}
- Deadpool: {"author":"nitwit.friends (https://sketchfab.com/nitwit.friends)","license":"CC-BY-4.0 (http://creativecommons.org/licenses/by/4.0/)","source":"https://sketchfab.com/3d-models/deadpool-dancing-0257cc47a19f46cd9f1e7dbf61b18dd7","title":"Deadpool Dancing"}
- MissGalaxy: {"author":"Donte_Loves_Art (https://sketchfab.com/Donte_Loves_Art)","license":"CC-BY-4.0 (http://creativecommons.org/licenses/by/4.0/)","source":"https://sketchfab.com/3d-models/miss-galaxy-32ca79bf7c4043dcbc36d28b22436303","title":"Miss Galaxy"}

nitwit.friendsのXbot multiple animations、CC BY 4.0: https://sketchfab.com/3d-models/xbot-multiple-animations-d96647512d9249b083d70e383944bdbf

glTFインポーターはクリップの名前(`Idle`、`Walking`、`Running`、`Jump`)を残します。プレイヤー専用の`PlayerXbot.gltf`は、372バイトの上書きトラックで、Jumpから腰の上昇を取り除き、しゃがみと着地の動きは残しています。実際のジャンプの高さは物理が決めます。展示のキャラクターは、元のアニメーションのままです。

市松模様は面の幾何法線に沿って投影されるので、平らな踏み面でマス目の高さの境目がまだらになることはありません。遠くのマス目には解析的なフィルターが効いています。
