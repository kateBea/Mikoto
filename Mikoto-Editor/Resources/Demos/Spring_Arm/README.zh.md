# 弹簧臂

使用弹簧臂组件的越肩跟随摄像机：与墙碰撞、自动换肩、跟随延迟、缩放和瞄准构图。

打开 `Scene/Spring_Arm.mktscn` 并按下 Play。用 WASD 行走（ Shift 奔跑，空格跳跃 ），右键环视，滚轮缩放，按 Q 换肩，按住左键瞄准。在层级面板中选中 *Orbit camera*，可以在运行时更改弹簧臂的设置。

## 如何搭建

摄像机 Actor 带有**弹簧臂**组件（ Add Component › Rendering › 弹簧臂 ），它的*目标*是玩家：把玩家从层级面板拖到该字段。在 Play 中，弹簧臂在物理和脚本的 LateUpdate 之后，每帧放置摄像机：

1. **轴心**在目标脚部上方*枢轴高度*处跟随，并按*跟随速度*平滑过渡。
2. **肩部**把轴心按 *Shoulder offset* 侧移（ 右或左 ），并按缩放在 *Height near* 与 *Height far* 之间上移。
3. **臂**从那里按视图的*偏航*和*俯仰*向后伸出 *Arm length*，摄像机沿着它看。

弹簧臂自己不读取鼠标。共用的 `ThirdPersonPlayer.cs` 发现摄像机上有弹簧臂，就把视图交给它：把目标设为所控制的角色，传入右键和滚轮（ `SpringArm.Orbit`、`SpringArm.Zoom` ），并相对臂的偏航行走。摄像机上的 `SpringArmDemo.cs` 增加了换肩按键和瞄准。

## 站点

### 碰撞

一条走廊，远端的顶棚较低。一个*探测半径*的球从轴心向摄像机扫过静态碰撞体；它停在哪里，摄像机就停在哪里。在里面环视：墙和顶棚会缩短臂长。缩短是瞬时的，所以摄像机绝不会看到墙内，伸回时则平滑过渡。

### 换肩

高墙与栏杆之间的小巷。走进去时，墙让右肩没有空间，所以开启*自动换肩*时，摄像机会在*换肩时间*内越过栏杆移到左侧。到墙的缺口处又换回来。Q 手动换肩（ `SpringArm.SwapShoulder` ）。

### 跟随延迟

跑上楼梯，从边缘跳下。*跟随速度*让轴心平滑地跟在角色后面，任何帧率下效果一致，所以跳跃、落地和台阶不会晃动视图。0 表示刚性跟随。

### 平滑伸回

一片细柱网格。臂经过每根柱子时都会缩短，之后平滑地伸长，而不是每过一根就猛地弹回。

### 瞄准

按住鼠标左键。`SpringArm.Aiming` 在*瞄准过渡时间*内把视图过渡到 *Aim arm length*、*Aim shoulder offset* 和*瞄准视野*，角色转向摄像机所看的方向。红点是 `SpringArm.GetAimPoint()`：准星下的点，由从摄像机射出、越过角色的光线找到。光束从角色的手连到那里，就像子弹应走的路线，所以即使枪不在摄像机处，也会打中准星所指。

## 设置（ 检查器，弹簧臂 ）

- **目标**、**枢轴高度**。
- **Arm length** 以及 **Min** 和 **Max arm length**（ 缩放范围 ）、**缩放灵敏度**。
- **偏航**和**俯仰**（ 初始视角 ），**Min** 和**最大俯仰**、**旋转速度**。
- **Shoulder offset**、**右肩**、**Height near** 和 **Height far**、**自动换肩**、**换肩时间**。
- **碰撞**、**探测半径**、**跟随速度**。
- **Aim arm length**、**Aim shoulder offset**、**瞄准视野**、**瞄准过渡时间**。
- **视野**：0 表示保留 Camera 组件自身的值。

## 脚本（ C# ）

- `SpringArmDemo.cs`：Q 换肩；按住左键会设置 `SpringArm.Aiming`，把瞄准标记放到 `SpringArm.GetAimPoint()`，并把光束拉到那里；同时更新准星和状态行。
- `ThirdPersonPlayer.cs`：各演示共用的角色控制器。摄像机上有弹簧臂时操控它；没有时运行自己的轨道摄像机。

`SpringArm` 类在 Lua 和 C++ 中也有（ Target、ArmLength、Yaw、Pitch、ShoulderOffset、RightShoulder、Aiming、FieldOfView、RotationSpeed、ZoomSensitivity、Orbit、Zoom、SwapShoulder、GetAimPoint ）。

## 说明

- 碰撞只扫描静态碰撞体，所以移动的物体和角色不会推动摄像机。
- 弹簧臂只在 Play 中移动摄像机；编辑时摄像机停在放置的位置。
