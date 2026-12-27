# 脚本高级

所有脚本功能以 C#、Lua 和 C++ 并排呈现，还有一个同时使用三种语言的小游戏。从世界选择器打开，按下 Play，然后点击游戏视图。

用 WASD 行走（ Shift 奔跑，空格跳跃 ）；按住鼠标右键环视，用滚轮缩放。R 让玩家回到起点。

## 站点

### 执行顺序

每个 Actor 依次带有 OrderThird、OrderFirst 和 OrderSecond。ExecutionOrder 决定一个类相对其他类何时运行：数值小的先，默认为 0（ C# 用 [ExecutionOrder]，Lua 用 ExecutionOrder = n，C++ 用 MKT_CLASS( ExecutionOrder = n ) ）。偏好设置 > Project > 脚本执行顺序 可按项目覆盖。

DisallowMultiple 禁止同一个 Actor 上出现第二份。

### 父级、子级与空间

子级的 LocalPosition 在父级空间中；Position 在世界空间中。转动父级，子级随之移动。

每个头都朝向你（ LookAt，Target 字段里是玩家 ），它的月亮是子级：局部位置从不改变，世界位置跟随头部。TransformPoint 把前者转换为后者。

### 时间缩放

Time.TimeScale 使游戏变慢或变快：DeltaTime、Elapsed、FixedUpdate 和协程等待都随之变化；UnscaledDeltaTime 和 UnscaledElapsed 不受影响（ 供菜单和暂停画面使用 ）。

T、Y 和 U 分别设为 C#、Lua 和 C++ 行为的 Scale，再按恢复为 1。看一切都慢下来，包括这里的宝石。

### 协程与 async

按 G：每个都从 3 倒数，然后等待你按住 K。C# 使用 async 方法（ await Awaitable.WaitForSecondsAsync ）；Lua 使用协程（ coroutine.yield( WaitForSeconds( 1 ) )，然后 WaitUntil ）；C++ 使用 C++20 协程（ co_await WaitForSeconds ）。

中途再按 G：旧的倒数停止（ StopCoroutine ）。

### 各种字段

选中一个立方体：检查器会显示每种字段，包括值（ bool、int、float、文本、向量、颜色、enum ）、引用（ Actor、组件、行为、文件 ）和列表，并带有 Header、Tooltip、Range、Min、Multiline 和隐藏字段。

在 Play 中更改它们：读数和颜色随之变化。

### 热重载

在 Play 中修改脚本并保存。Lua 立即重新加载；C# 和 C++ 在后台重新构建（ 窗口 > 编译状态 ）然后替换。运行中的行为保留它们的字段：Count 继续累加。

试一试：编辑 HotReload.cs、HotReload.lua 或 HotReload.hh 中的 Message 或发光颜色，然后保存。

### 脚本图

脚本图是用节点绘制的行为（ 窗口 > 脚本图 ）。它编译成 Lua，像 Lua 行为一样运行。

这个立方体运行 Graphs/SpinOnKey.mkscriptgraph：按住 M 它就转动。打开文件可以看到节点：Update、Input.GetKey、Branch、Get Rotation、Add Vector3、Set Rotation。

### 宝石游戏

在时间用完之前收集 12 颗宝石。炮塔会向你开火：中三发就输掉这一轮。按 Enter 开始。

一个游戏三种语言：GemGame 和 PlayerHealth 是 C#，每个 Gem 是 Lua，每个 Turret 是 C++。规则（ C# ）和炮塔调校（ C++ ）是 Assets/Data 中可编写脚本的资源。

## 宝石游戏（ 站点以东 ）

在竞技场按 Enter，在时间用完之前收集 12 颗宝石，并避开炮塔的弹丸。

- `GemGame` 和 `PlayerHealth`（ C# ）负责回合、HUD 和生命；它们的规则是 `GameRules` 资源（ `Assets/Data/CSharp/Easy` 和 `Hard` ）。
- `Gem`（ Lua ）旋转、上下浮动，并在 OnTriggerEnter 时隐藏自己。
- `Turret`（ C++ ）瞄准并发射弹丸的副本；它的 `TurretTuning` 资源（ `Assets/Data/Cpp/Calm` 和 `Fierce` ）是原生的可编写脚本资源。

这些行为只通过场景沟通（ 激活的宝石、触发器接触 ），所以各语言互不依赖。
