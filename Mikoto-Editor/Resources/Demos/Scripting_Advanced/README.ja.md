# スクリプト上級

スクリプトの全機能をC#、Lua、C++で並べ、3つの言語を一緒に使う小さなゲームも付けました。ワールド選択から開き、Playを押して、ゲームビューをクリックしてください。

WASDで歩きます( Shiftで走る、Spaceでジャンプ )。マウスの右ボタンを押したまま視点を回し、ホイールでズームします。Rでスタートに戻ります。

## ステーション

### 実行順序

どのアクターにも、OrderThird、OrderFirst、OrderSecondがこの順で付いています。クラスがほかより先に動くか後に動くかはExecutionOrderで決まり、小さいほど先、既定は0です( C#は[ExecutionOrder]、LuaはExecutionOrder = n、C++はMKT_CLASS( ExecutionOrder = n ) )。環境設定 > Project > スクリプトの実行順序で、プロジェクトごとに上書きできます。

DisallowMultipleを付けると、同じアクターに2つ目は付けられません。

### 親、子、空間

子のLocalPositionは親の空間、Positionはワールドの位置です。親を回すと、子も一緒に動きます。

頭はあなたのほうを向きます( LookAt。Targetフィールドにプレイヤーが入っています )。月はその子なので、ローカル位置は変わらず、ワールド位置は頭についていきます。TransformPointで、片方からもう片方へ変換できます。

### 時間の速さ

Time.TimeScaleで、ゲームを遅くも速くもできます。DeltaTime、Elapsed、FixedUpdate、コルーチンの待ち時間はそれに従います。UnscaledDeltaTimeとUnscaledElapsedは従わないので、メニューやポーズ画面で使います。

T、Y、Uで、C#、Lua、C++のビヘイビアのScaleに設定し、もう一度押すと1に戻ります。ここの宝石も含めて、すべてがゆっくりになるのを見てください。

### コルーチンとasync

Gを押すと、それぞれが3から数え下ろし、Kを押すのを待ちます。C#はasyncメソッド( await Awaitable.WaitForSecondsAsync )、Luaはコルーチン( coroutine.yield( WaitForSeconds( 1 ) )のあとWaitUntil )、C++はC++20のコルーチン( co_await WaitForSeconds )です。

途中でもう一度Gを押すと、前の数え下ろしが止まります( StopCoroutine )。

### あらゆる種類のフィールド

立方体を選ぶと、インスペクターにすべての種類のフィールドが出ます。値( bool、int、float、テキスト、ベクトル、色、enum )、参照( アクター、コンポーネント、ビヘイビア、ファイル )、リストがあり、Header、Tooltip、Range、Min、Multiline、隠しフィールドも使われています。

Play中に変えると、表示と色が変わります。

### ホットリロード

Play中にスクリプトを変えて保存してください。Luaはすぐに読み直され、C#とC++は裏でビルドされて( ウィンドウ > ビルド状況 )入れ替わります。動いているビヘイビアのフィールドは残るので、Countは続きから数えます。

試してみてください。HotReload.cs、HotReload.lua、HotReload.hhのどれかで、Messageか光の色を変えて保存します。

### スクリプトグラフ

スクリプトグラフは、ノードで描いたビヘイビアです( ウィンドウ > スクリプトグラフ )。Luaにコンパイルされ、Luaのビヘイビアと同じように動きます。

この立方体はGraphs/SpinOnKey.mkscriptgraphを動かしていて、Mを押している間は回ります。ファイルを開くと、Update、Input.GetKey、Branch、Get Rotation、Add Vector3、Set Rotationのノードが見られます。

### 宝石のゲーム

時間切れになる前に12個の宝石を集めてください。砲台が撃ってきます。3発当たるとそのラウンドは負けです。Enterで始まります。

1つのゲームに3つの言語です。GemGameとPlayerHealthはC#、GemはLua、TurretはC++です。ルール( C# )と砲台の調整( C++ )は、Assets/Dataにあるスクリプタブルアセットです。

## 宝石のゲーム( ステーションの東 )

アリーナでEnterを押し、砲台の弾をよけながら、時間内に12個の宝石を集めます。

- `GemGame`と`PlayerHealth`( C# )が、ラウンド、HUD、ライフを受け持ちます。ルールは`GameRules`アセットです( `Assets/Data/CSharp/Easy`と`Hard` )。
- `Gem`( Lua )は、回り、上下に揺れ、OnTriggerEnterで自分を隠します。
- `Turret`( C++ )は、狙いを付けて弾のコピーを撃ちます。`TurretTuning`アセット( `Assets/Data/Cpp/Calm`と`Fierce` )は、ネイティブのスクリプタブルアセットです。

ビヘイビアどうしは、シーンを通してだけやり取りします( 有効な宝石、トリガーとの接触 )。そのため、言語は互いに独立しています。
