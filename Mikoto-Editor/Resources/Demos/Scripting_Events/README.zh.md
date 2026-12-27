# 脚本事件

脚本会收到的关于周围事件的消息，每一组有一个站点。

打开 `Scene/Scripting_Events.mktscn` 并按下 Play。用 WASD 行走（ Shift 奔跑，空格跳跃 ），按住鼠标右键环视，用左键点击物体。左上角的列表会实时显示收到的消息。

## 站点

### 指针

`OnMouseEnter`、`OnMouseExit`、`OnMouseDown`、`OnMouseDrag`、`OnMouseUp`。指向方块，按住一个并拖动来旋转它。

### 在视野中

`OnBecameVisible`、`OnBecameInvisible`。把目光从雕像移开，再看回来。

### 推动

角色碰到的每样东西都会触发 OnControllerColliderHit。朝箱子走过去。

### 会断的关节

`OnJointBreak`。每次点击重物都会增加 15 公斤，直到绳子断掉；几秒后会换上新绳。

### 播放结束

`OnAudioFinished`、`OnParticleSystemStopped`。点击一口钟：每口钟都会引发下一口。爆发特效在最后一个粒子消失后，会在别处重新开始。（ `OnVideoFinished` 对视频同样有效。 ）

### 层级

`OnTransformParentChanged`、`OnTransformChildrenChanged`。点击一个光球把它挂到旋转的篮子上，再点一次放开。

### 其他语言

C# 读取并修改一个 Lua 行为的字段，还会在游戏运行时给立方体加上一个 C# 行为和一个 Lua 行为。点击控制台。

### 会碰撞的图层

点击控制台：小球所在的图层和闸门的图层不再碰撞，小球便穿过去落下。

应用程序自身的消息也会出现在列表中：点击另一个窗口触发 `OnApplicationFocus`，最小化构建好的游戏触发 `OnApplicationPause`。`OnApplicationQuit` 在 Play 结束时写入控制台。

## 说明

- 行为只要有同名方法就会收到消息；没有行为监听的消息不产生任何开销。
- 鼠标消息发给指针下最靠前的碰撞体所属的 Actor。触发器和 Ignore Raycast 图层不算在内。
- 哪些图层会碰撞由偏好设置 > Assets > 标签和层中的表格决定。`Physics.IgnoreLayerCollision` 只在当前运行的游戏中更改它。
- 检查器中的每个关节都有 `BreakForce`；0 表示永不断裂。

## 脚本

`Assets/Scripts/CSharp` 中每个站点有一个类（ `PointerBlock`、`ShyStatue`、`PushCrates`、`OverloadedRope`、`BellRelay`、`PuffLoop`、`Basket`、`BasketOrb`、`LanguageBridge`、`LayerGate` ），还有列表（ `EventLog` ）和共用的玩家脚本。`Assets/Scripts/Lua` 中有第 7 站使用的 `Counter` 和 `Bobbing`。
