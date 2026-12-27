# スクリプト中級

スクリプトどうしの連携です。互いを使うビヘイビア、物理、コルーチン、新しいアクター、エンジンのコンポーネント、入力アクション、スクリプタブルアセットの7つのステーションがあり、それぞれをC#、Lua、C++で並べています。ワールド選択から開き、Playを押して、ゲームビューをクリックしてください。

WASDで歩きます( Shiftで走る、Spaceでジャンプ )。マウスの右ボタンを押したまま視点を回し、ホイールでズームします。Rでスタートに戻ります。

## ステーション

### 1つのアクターに複数のビヘイビア

1つのアクターに、どの言語のビヘイビアでもいくつでも付けられます。コンポーネントと同じように見つけられます。C#ではGetComponent<Spinner>()、Luaではactor:GetBehaviour( "Spinner" )、C++ではGetBehaviour<Spinner>( actor )です。RequireComponentを使うと、必要なものも一緒に付きます。

どの立方体にもSpinnerとSpinBoosterが付いています。Bを押し続けると、SpinBoosterがSpinnerを速くし、立方体を光らせます。

### スクリプトからの物理

Physics.Raycastは、レイが当たったものを見つけます。スキャナーが首を振り、光線は柱( またはあなた )で止まります。Vを押すと、木箱がRigidbody.AddForceで跳ね、着地のたびにOnCollisionEnterが知らせます。パッドに乗るとOnTriggerEnterとOnTriggerExitです。トリガーのコライダーは、衝突する代わりに重なりを知らせます。

### コルーチン

コルーチンは、待つことのできる関数です。C#ではIEnumeratorとyield、Luaではcoroutine.yield、C++ではco_awaitを使います。StartCoroutineで始まり、WaitForSeconds、WaitUntil、WaitWhileでフレームをまたいで待ちます。

ライトは、Updateにタイマーを置かず、1つのループで色を変えていきます。Pを押している間は赤のままです( WaitWhile )。

### アクターを作る、消す

Actor.Instantiateは、子、コンポーネント、ビヘイビアごとアクターをコピーし、Actor.Destroyは消します。噴水は、隠してあるボールをプールがいっぱいになるまでコピーし、そのあとはいちばん古いボールをSetActiveで使い回します。いっぱいになれば、新しいアクターは作りません。

Xを押すと、プールが壊されて、また満たされます。

### エンジンのコンポーネント

スクリプトはエンジンのコンポーネントを動かします。ランプがちらつき( Light )、J、K、Lで踊り手が踊りを変え( Animator.CrossFade )、パーティクルが出て( ParticleSystem.Restart )、チャイムが鳴り( AudioSource.PlayClip )、押した回数が画面に出ます( Canvas.SetText、右上 )。

### 入力アクション

入力アクションは、どのキーかではなく、プレイヤーが何をするかに名前を付けます。プロジェクト設定 > Input actionsで、Horizontal、Vertical、Jumpを、WASD、矢印キー、ゲームパッドの左スティックと下ボタンに割り当てています。読むのはInput.GetAxisとGetActionDownで、名前を使います。

歩くか、矢印キーかゲームパッドを使うと、円盤がアクションに合わせて動きます。

### スクリプタブルアセット

スクリプタブルアセットは、独立したファイルに入ったデータです( UnityのScriptableObject )。ここではColorSchemeクラスと、それから作ったWarmとCoolのファイルです( Assets/Data )。ランプのSchemeLampがファイルを1つ指し、同じファイルを指すランプは同じデータを共有します。

Play中にファイルを開き( コンテンツブラウザーでダブルクリック )、色を変えてください。それを使うランプがすべて変わります。

## スクリプトの場所

- C#: `Assets/Scripts/CSharp`、Lua: `Assets/Scripts/Lua`、C++: `Assets/Scripts/Cpp`。
- `Assets/Audio/Chime.wav`は、このデモのために合成した鐘の音です。

プレイヤーは共通のC#ビヘイビア`ThirdPersonPlayer`です。
