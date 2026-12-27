# シーンの流れ

UnrealのゲームプレイフレームワークをMikotoで再現しました。すべてのレベルをまたいで生き続けるGame Instance、レベルごとのGameModeとGameState、出し入れされるサブシーン、シーン間のフェード、ロード画面があります。

最初にタイトルシーンが開きます。Enterを押すとロード画面にフェードし、裏でレベル1を読み込んでから、レベル1へ移ります。コインを集めて緑の出口に乗るとレベル2へ。レベル2の出口はタイトルに戻り、そこで合計が表示されます。

レベル1のオレンジのパッドは、ボーナスルーム( `Scene/Bonus_Room.mktscn` )をレベルの横に読み込み、また外します。

## ステーション

### レベル1

5枚のコインと緑の出口です。上の合計はGameInstanceSubsystemのものなので、次のレベルでも数え続けます。このレベルのGameModeとGameStateは、レベルと一緒に終わります。オレンジのパッドでボーナスルームが現れます。

### レベル2

同じルールを新しく作り直したものです。出口はタイトルに戻ります。

## どこで何が動くか

- `FlowGame`はGame Instanceです( プロジェクト設定 > Game classes )。Playとともに始まり、Playとともに終わります。
- `ScoreSubsystem`はGameInstanceSubsystemです。自動で作られ、`SceneManager.LoadScene`をまたいでコインとレベルを覚えています。
- `LevelMode`( 既定のGameMode )と`LevelState`( 既定のGameState )は、レベルごとに作り直されます。`Goal`はGameModeにレベルの終了を頼み、`Coin`はGameStateで数えます。
- `StreamSwitch`は`SceneManager.LoadSceneAdditive`と`UnloadScene`を、`TitleMenu`は`SceneManager.LoadSceneWithLoadingScreen`を呼びます。`LoadingScreen`は`SceneManager.LoadingProgress`を表示します。
- Play中は、ヒエラルキーの`Game`の下にゲームの層が見えます: `Game Instance`、`Level rules`、`Screen fade`。

WASDで歩き、Shiftで走り、Spaceでジャンプします。マウスの右ボタンを押したまま視点を回します。
