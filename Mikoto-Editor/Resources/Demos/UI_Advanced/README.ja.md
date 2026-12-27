# UI 上級

RmlUiのドキュメントとC#で作った、ゲームのUI一式です。タブ、設定、エフェクト、クレジットのあるタイトル画面、体力やカウンターや通知のHUD、持ち物、ワールドのパネルにある店、1文字ずつ出るセリフと選択肢の会話、コードで組み立てたポーズメニューがあります。ワールド選択から開き、Playを押して、ゲームビューをクリックしてください。

## 遊び方

タイトル画面から始めます。WASDで歩き、マウスの右ボタンを押したまま視点を回します。8つの結晶を拾い、店で売り( パネルをクリック )、王冠を買い、Eで案内人と話してください。Iで持ち物、Escでポーズです。赤いパッドには乗らないでください。

## 画面

どの画面も、**UI ドキュメント**コンポーネントと、それを動かすC#ビヘイビアを持つアクターです。`GameState.cs`を共有していて、モード( 入力を受けるのは一度に1画面 )、体力、結晶、コイン、アイテム、通知が入っています。

1. **タイトル**( `UI/Title.rml`、`TitleScreen.cs` ): タブの切り替えはマークアップだけです( `data-event-click="tab = 'settings'"`と`data-if` )。設定は双方向に結ばれ( スライダーとドロップダウンは`data-value`、チェックボックスは`data-checked` )、スクリプトはApplyのときに読んで`GameSettings`へ渡すだけです。クレジットは、スクロールする箱の中のデータリストです。カードはすりガラス( `backdrop-filter: blur` )で`box-shadow`が付き、**エフェクト**タブには、影、`filter`、`mask-image`、`backdrop-filter`、角丸や回転した形での切り抜きが1枚ずつ並びます。
2. **HUD**( `UI/Hud.rml`、`Hud.cs` ): 体力がバーの幅を決め、少なくなると脈打つクラスが付きます( `data-style-width`、`data-class-low` )。通知はデータリストで、新しい行は滑り込んできます。危険な場所では画面の縁が赤くなります。bodyには`pointer-events: none`を付けています。
3. **持ち物**( `UI/Inventory.rml`、`InventoryWindow.cs` ): データリストから作った格子です。枠をクリックすると`select(i)`が呼ばれ、スクリプトは`TakeEvent( "select" )`で受け取り、`EventArgument`を読みます。
4. **店**( `UI/Shop.rml`、`ShopPanel.cs` ): 売店にあるワールドパネルです。行はデータリストで、`buy(i)`ボタンはコインが足りない間グレーになります( `data-class-poor="item.price > coins"` )。
5. **会話**( `UI/Dialogue.rml`、`DialogueBox.cs` ): セリフは`SetText`で1文字ずつ出ます。選択肢は`SetRml`でページに書き込んだボタンです。
6. **ポーズ**( `PauseMenu.cs` ): ファイルはなく、後ろでゲームがぼけます。`UiBuilder`がコードでRMLを書き、`LoadRml`が表示します。Save as RMLを押すと`Assets/UI/PauseMenu.rml`に保存されます。Play中にアクターを選んでいれば、インスペクターのファイルとして保存でも同じことができ、ファイルも開きます。

## スタイル

`UI/Common.rcss`は部品の見た目( RmlUiには既定のスタイルがありません )、`UI/Game.rcss`は共通のアニメーションで、画面ごとに自分のシートもあります。グラデーション( `linear-gradient`、`radial-gradient` )、トランジション、キーフレームアニメーションはCSSです。Play中に`.rml`か`.rcss`を保存すると、ゲームビューが読み直し、スクリプトの入れたデータはそのまま残ります。UI ドキュメントの**要素を検査**をオンにすると、RmlUiの要素ツリーが見られます。

UI Basicでは、同じ部品を1つずつ、C#、Lua、C++で見られます。
