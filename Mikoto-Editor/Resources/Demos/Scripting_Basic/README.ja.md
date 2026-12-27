# スクリプト入門

Mikotoのスクリプトの最初の一歩です。5つのステーションで、同じ小さなクラスをC#、Lua、C++で並べて動かします。ワールド選択から開き、Playを押して、ゲームビューをクリックしてください。

WASDで歩きます( Shiftで走る、Spaceでジャンプ )。マウスの右ボタンを押したまま視点を回し、ホイールでズームします。Rでスタートに戻ります。

## ステーション

### ライフサイクル

ビヘイビアは、アクターに付けるクラスです。エンジンは、Unityと同じ順序で、メッセージを名前で呼びます。作られるときにAwakeとOnEnable、最初のフレームの前にStart、そのあとFixedUpdate( 物理ステップ )、毎フレームのUpdateとLateUpdate、最後にOnDisableとOnDestroyです。

下のログは、どれも同じクラスをC#、Lua、C++で書いたものです( LifecycleLog )。Zを押すと、それぞれが2秒間自分を無効にします( OnDisable、OnEnable )。

### トランスフォームと時間

Transformは、アクターの場所を持ちます。LocalPosition、LocalEulerAngles、LocalScaleとそのワールド版、そしてRotate、Translate、LookAtです。

Updateはフレームごとに1回動きますが、フレームの長さは変わります。速度にTime.DeltaTime( 前のフレームからの秒数 )を掛けると、1秒あたりの動きになります。Time.ElapsedはPlayを始めてからの時間です。

どの立方体もSpinnerを動かしています。Rotateと、Time.Elapsedのサインです。

### 入力

Inputは、ゲームビューにフォーカスがある間、キーボード、マウス、ゲームパッドを読みます。押している間はGetKey、押したフレームと離したフレームだけはGetKeyDownとGetKeyUp、ほかにMousePosition、GetMouseButtonがあります。

J、K、Lを押し続けると、C#、Lua、C++の立方体が跳ねます( KeyHopper )。上の表示には、Inputが見ているものが出ます。

### Debugとコンソール

Debug.Log、Debug.LogWarning、Debug.LogErrorは、レベルごとの色でコンソールに書きます。Luaのprintも同じです。スクリプトのエラーは、投げた行と一緒に1度だけ出ます。

Nを押すと、各球のGreeterがすべてのレベルでログを書きます。コンソール( Window > Console )を開いて読んでください。

### インスペクターのフィールド

ビヘイビアのフィールドはインスペクターに出ます。C#ではpublicのフィールド、LuaではProperties、C++ではMKT_PROPERTYのメンバーです。Header、Tooltip、Rangeも使えます。保存した値はPlayで戻ります。

Play中に立方体を選んで、Tint、Speed、Amplitude、Labelを変えてください。動いているビヘイビアが、すぐに新しい値を使います。

## スクリプトの場所

- C#: `Assets/Scripts/CSharp`( 1つのプロジェクト`Mikoto.Scripts.csproj`。エディターが裏でビルドします )
- Lua: `Assets/Scripts/Lua`( 1ファイルに1クラス )
- C++: `Assets/Scripts/Cpp`( 1つのモジュール。エディターがCMakeでビルドします。インスペクターに見せるものはMKT_マクロで示します )

プレイヤーは共通のC#ビヘイビア`ThirdPersonPlayer`です。続きはScripting MediumとScripting Advancedにあります。
