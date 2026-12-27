# スクリプトの道具箱

ゲームを作るときにスクリプトが使う道具です。デバッグ描画、タグ、レイヤー、プレイ中のコンポーネント追加があります。

`Scene/Scripting_Toolkit.mktscn`を開いてPlayを押してください。WASDで歩き( Shiftで走る、Spaceでジャンプ )、マウスの右ボタンで周りを見ます。各ステーションのスクリプトが見ているものは*Try it*に出ます。スクリプトはすべて`Assets/Scripts/CSharp`にあり、同じ呼び出しがLuaとC++にもあります( `Scripting.md`の表を見てください )。

## プロジェクト設定

*プロジェクト設定 › タグとレイヤー*に、このプロジェクトのタグとレイヤー名があります。Unityでおなじみのタグに加えて、**Pickup**、**Hazard**、**Crate**があり、レイヤー2は**Glass**、レイヤー3は**Targets**という名前です。レイヤー0( Default )とレイヤー1( Ignore Raycast )は初めからあります。アクターを選ぶと、インスペクターの名前の下にタグとレイヤーが出ます。

## ステーション

### デバッグ描画

( *Scanner / post*の`DebugScanner.cs` )。扇形のレイが柱の周りを回ります。毎フレーム`Physics.Raycast`で飛ばして描きます。当たれば緑の`Debug.DrawLine`と`Debug.DrawSphere`の点、外れれば赤い`Debug.DrawRay`を全長で描きます。`Debug.DrawBox`はスキャナーの頭を囲みます。長さを指定しない線は、描いたフレームだけ見えるので、スクリプトは毎フレーム描いています。足跡は違います。0.4秒ごとに4秒間続く`DrawSphere`を置くので、1つずつひとりでに消えます。線はエディターだけに出て、ビルドしたゲームでは省かれます。

### タグ

( *Tag radar*の`TagRadar.cs` )。光る玉には*Pickup*、赤いブロックには*Hazard*のタグが付いています。毎フレーム`Actor.FindActorsWithTag( "Pickup" )`で残っている玉を探し、9 m以内のものには胸からレーダーの線が伸び、触れると拾えます( `Actor.Destroy` )。赤いブロックは固体です。周りの`Physics.OverlapSphere`が触れているものを返し、`CompareTag( "Hazard" )`で危険なものを選びます。プレイヤー自身は`Actor.FindWithTag( "Player" )`で見つけます。

### レイヤー

( *Laser*の`LayerLaser.cs` )。レーザーは、*Ignore Raycast*の紫の幽霊ブロック、*Glass*の青いガラス、*Targets*の赤い的を通り、*Default*の壁へ向かいます。*Laser hits*でレイのレイヤーマスクを変えられます。光線は、マスクに含まれるレイヤーの最初のボディで止まり、その名前とレイヤーが*Try it*に出ます( `LayerMask.LayerToName` ):

- **default**( `LayerMask.DefaultRaycastLayers`、マスクなしのときに使われるもの ): Ignore Raycast以外のすべてのレイヤーです。幽霊を通り抜け、ガラスで止まります。
- **Targets only**( `LayerMask.GetMask( "Targets" )` ): ガラスを通り抜けて、的に届きます。
- **Default only**: まっすぐ壁まで届きます。
- **Glass and Targets**( `GetMask( "Glass, Targets" )` ): またガラスで止まります。
- **Everything**( `LayerMask.Everything` ): 幽霊でも止まります。光線の中に立ってみてください。あなたはDefaultなので、Targets onlyとGlass and Targets以外のすべてをさえぎります。

### AddComponent

( *Workshop console*の`ComponentWorkshop.cs` )。棚の木箱にはボックスコライダーがあり、Rigidbodyはないので、静的なボディです。コンソールの近くで:

- **E**でパッドの上にコピーし( `Actor.Instantiate` )、コピーに*Crate*タグを付け、Rigidbodyを加えます( `AddComponent<Rigidbody>()` )。Add Componentメニューのものと同じく、新しいRigidbodyは初めはキネマティックなので、スクリプトが`IsKinematic = false`にすると木箱が落ちます。
- **T**で、いちばん新しい木箱にLightを付けるか( `AddComponent<Light>()`のあと、色、強さ、範囲を設定 )、外します( `RemoveComponent<Light>()` )。
- **X**で、Crateタグの付いたすべてのアクターからRigidbodyを外します。その場で固まりますが、固体のままです。青い点は落とす位置です。12個を超えると、いちばん古いものが消えます。
