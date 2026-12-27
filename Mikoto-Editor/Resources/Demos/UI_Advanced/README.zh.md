# UI 高级

用 C# 和 RmlUi 文档制作的一整套游戏界面：带标签页、设置、特效和制作人员的标题画面，带生命值、计数和通知的 HUD，物品栏，世界面板上的商店，逐字显示并带选项的对话，以及用代码构建的暂停菜单。从世界选择器打开，按下 Play，然后点击游戏视图。

## 玩法

从标题画面开始。用 WASD 行走，按住鼠标右键环视。拾取八颗水晶，在商店出售（ 点击它的面板 ），买下皇冠，按 E 与向导交谈。I 打开物品栏，Esc 暂停。别踩红色踏板。

## 各个界面

每个界面都是一个 Actor，带有 **UI 文档**组件和驱动它的 C# 行为。它们共用 `GameState.cs`：模式（ 同一时间只有一个界面接收输入 ）、生命值、水晶、金币、物品和通知。

1. **标题**（ `UI/Title.rml`、`TitleScreen.cs` ）：标签页只靠标记切换（ `data-event-click="tab = 'settings'"` 和 `data-if` ）。设置为双向绑定（ 滑块和下拉框用 `data-value`，复选框用 `data-checked` ），所以脚本只在按下 Apply 时读取并传给 `GameSettings`。制作人员名单是滚动框中的数据列表。卡片是磨砂玻璃（ `backdrop-filter: blur` ），带 `box-shadow`；**效果**标签页为每种图层效果展示一块：阴影、`filter`、`mask-image`、`backdrop-filter`，以及裁剪成圆角和旋转的形状。
2. **HUD**（ `UI/Hud.rml`、`Hud.cs` ）：生命值控制血条宽度，以及生命值低时会脉动的类（ `data-style-width`、`data-class-low` ）；通知是数据列表，新的一行会滑入；处于危险中时显示红色边框。它的 body 设有 `pointer-events: none`。
3. **物品栏**（ `UI/Inventory.rml`、`InventoryWindow.cs` ）：由数据列表生成的格子；点击格子会调用 `select(i)`，脚本用 `TakeEvent( "select" )` 接收，并从 `EventArgument` 读取。
4. **商店**（ `UI/Shop.rml`、`ShopPanel.cs` ）：售货亭上的世界面板。每行来自数据列表，带有 `buy(i)` 按钮，金币不足时变灰（ `data-class-poor="item.price > coins"` ）。
5. **对话**（ `UI/Dialogue.rml`、`DialogueBox.cs` ）：台词用 `SetText` 逐字显示，选项是用 `SetRml` 写入页面的按钮。
6. **暂停**（ `PauseMenu.cs` ）：没有文件；游戏在它后面变模糊。`UiBuilder` 用代码写出 RML，`LoadRml` 显示它。Save as RML 把它写入 `Assets/UI/PauseMenu.rml`；在 Play 中选中该 Actor 时，检查器的“另存为文件” 也能做到，并会打开该文件。

## 样式

`UI/Common.rcss` 定义控件样式（ RmlUi 没有默认样式 ），`UI/Game.rcss` 包含共用动画，每个界面还有自己的样式表。渐变（ `linear-gradient`、`radial-gradient` ）、过渡和关键帧动画都是 CSS。在 Play 中保存任何 `.rml` 或 `.rcss` 文件：游戏视图会重新加载，并保留脚本设置的数据。在 UI 文档上勾选**检查元素**，可以看到 RmlUi 的元素树。

UI Basic 用 C#、Lua 和 C++ 逐个展示同样的部件。
