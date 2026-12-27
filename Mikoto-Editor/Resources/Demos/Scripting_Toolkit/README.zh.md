# 脚本工具箱

制作游戏时脚本会用到的工具：调试绘制、标签、图层，以及运行时添加组件。

打开 `Scene/Scripting_Toolkit.mktscn` 并按下 Play。用 WASD 行走（ Shift 奔跑，空格跳跃 ），按住鼠标右键环视。*Try it* 显示每个站点的脚本所看到的内容。所有脚本都在 `Assets/Scripts/CSharp` 中；Lua 和 C++ 也有同样的调用（ 见 `Scripting.md` 中的表格 ）。

## 项目设置

*项目设置 › 标签和层*保存本项目的标签和图层名称。除了 Unity 常见的标签，还有 **Pickup**、**Hazard** 和 **Crate**，并把图层 2 命名为 **Glass**，图层 3 命名为 **Targets**。图层 0（ Default ）和图层 1（ Ignore Raycast ）是内置的。选中一个 Actor，检查器中名称下方会显示它的标签和图层。

## 站点

### 调试绘制

（ *Scanner / post* 上的 `DebugScanner.cs` ）。一扇光线绕柱子旋转。每帧用 `Physics.Raycast` 投射并绘制：击中时用绿色 `Debug.DrawLine` 画到击中点，并在那里用 `Debug.DrawSphere` 画点；未击中时用红色 `Debug.DrawRay` 画满全长。`Debug.DrawBox` 勾出扫描仪的头部。没有持续时间的线只显示一帧，所以脚本每帧都画。你的足迹不同：每 0.4 秒画一个持续 4 秒的 `DrawSphere`，所以每一点会自行消失。这些线只在编辑器中显示；构建的游戏会跳过它们。

### 标签

（ *Tag radar* 上的 `TagRadar.cs` ）。发光的光球带有 *Pickup* 标签，红色方块带有 *Hazard*。每帧用 `Actor.FindActorsWithTag( "Pickup" )` 找出剩下的光球：9 米以内的会从你胸口连出一条雷达线，走进去就能拾取（ `Actor.Destroy` ）。红色方块是实体：围绕你的 `Physics.OverlapSphere` 返回你碰到的东西，`CompareTag( "Hazard" )` 从中挑出危险物。玩家自身用 `Actor.FindWithTag( "Player" )` 找到。

### 图层

（ *Laser* 上的 `LayerLaser.cs` ）。激光沿通道射出，依次经过 *Ignore Raycast* 图层的紫色幽灵方块、*Glass* 图层的蓝色玻璃和 *Targets* 图层的红色靶子，直到 *Default* 图层的墙。*Laser hits* 更改光线的图层遮罩。光束停在第一个图层属于遮罩的物体上，*Try it* 会显示它的名称和图层（ `LayerMask.LayerToName` ）：

- **default**（ `LayerMask.DefaultRaycastLayers`，查询不带遮罩时使用 ）：除 Ignore Raycast 外的所有图层，所以穿过幽灵方块，停在玻璃上；
- **Targets only**（ `LayerMask.GetMask( "Targets" )` ）：穿过玻璃直达靶子；
- **Default only**：直达墙面；
- **Glass and Targets**（ `GetMask( "Glass, Targets" )` ）：又停在玻璃上；
- **Everything**（ `LayerMask.Everything` ）：连幽灵方块也会挡住。站进光束里：你在 Default 图层，所以除了 Targets only 和 Glass and Targets，其他遮罩都会被你挡住。

### AddComponent

（ *Workshop console* 上的 `ComponentWorkshop.cs` ）。架子上的箱子有盒形碰撞体而没有 Rigidbody，所以是静态物体。在控制台旁：

- **E** 把它复制到踏板上方（ `Actor.Instantiate` ），给副本加上 *Crate* 标签，并添加 Rigidbody（ `AddComponent<Rigidbody>()` ）。新的 Rigidbody 一开始是运动学的，与 Add Component 菜单添加的一样，所以脚本设置 `IsKinematic = false`，箱子便落下；
- **T** 给最新的箱子加上 Light（ `AddComponent<Light>()`，再设置颜色、强度和范围 ），或把它移除（ `RemoveComponent<Light>()` ）；
- **X** 移除所有带 Crate 标签的 Actor 的 Rigidbody：它们定在原处，仍是实体。蓝点标出落点。超过十二个箱子后，最旧的会消失。
