# スクリプトのイベント

周りで起こることについてスクリプトが受け取るメッセージを、グループごとのステーションで見られます。

`Scene/Scripting_Events.mktscn`を開いてPlayを押してください。WASDで歩き( Shiftで走る、Spaceでジャンプ )、マウスの右ボタンで周りを見て、左ボタンでものをクリックします。左上のリストに、届いたメッセージが順に出ます。

## ステーション

### ポインター

`OnMouseEnter`、`OnMouseExit`、`OnMouseDown`、`OnMouseDrag`、`OnMouseUp`です。ブロックを指して押し、ドラッグすると回ります。

### 視界の中

`OnBecameVisible`と`OnBecameInvisible`です。像から目をそらして、また見てください。

### 押す

OnControllerColliderHitは、キャラクターが触れたものすべてについて届きます。木箱に向かって歩いてください。

### 壊れるジョイント

`OnJointBreak`です。おもりをクリックするたびに15 kg増え、やがてロープが切れます。数秒後に新しいロープが支えます。

### 再生の終わり

`OnAudioFinished`と`OnParticleSystemStopped`です。鐘をクリックすると、次の鐘が順に鳴ります。バーストは、最後のパーティクルが消えると別の場所でまた始まります。( `OnVideoFinished`は動画で同じように動きます。 )

### 階層

`OnTransformParentChanged`と`OnTransformChildrenChanged`です。玉をクリックすると回るかごに付き、もう一度クリックすると離れます。

### ほかの言語

C#がLuaのビヘイビアのフィールドを読み書きし、ゲーム中に立方体へC#とLuaのビヘイビアを追加します。コンソールをクリックしてください。

### 衝突するレイヤー

コンソールをクリックすると、ボールのレイヤーとゲートのレイヤーが衝突しなくなり、ボールがすり抜けて落ちます。

アプリケーションのメッセージもリストに出ます。別のウィンドウをクリックすると`OnApplicationFocus`、ビルドしたゲームを最小化すると`OnApplicationPause`です。`OnApplicationQuit`は、Playが終わるときにコンソールに書き込みます。

## メモ

- メッセージと同じ名前のメソッドがあれば、ビヘイビアに届きます。誰も聞いていないものに負荷はかかりません。
- マウスのメッセージは、ポインターの下でいちばん手前のコライダーを持つアクターに届きます。トリガーとIgnore Raycastレイヤーは数えません。
- どのレイヤーが衝突するかは、環境設定 > Assets > タグとレイヤーの表で決めます。`Physics.IgnoreLayerCollision`は、動いているゲームの間だけ変更します。
- `BreakForce`は、インスペクターのどのジョイントにもあります。0なら壊れません。

## スクリプト

`Assets/Scripts/CSharp`には、ステーションごとのクラス( `PointerBlock`、`ShyStatue`、`PushCrates`、`OverloadedRope`、`BellRelay`、`PuffLoop`、`Basket`、`BasketOrb`、`LanguageBridge`、`LayerGate` )、リスト( `EventLog` )、共通のプレイヤーがあります。`Assets/Scripts/Lua`には、ステーション7の`Counter`と`Bobbing`があります。
