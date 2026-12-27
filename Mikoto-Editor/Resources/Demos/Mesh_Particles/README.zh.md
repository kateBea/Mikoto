# 网格粒子

从静止或动画网格表面产生的粒子，以及数值可由 Actor 和脚本更改的特效。

打开 `Scene/Mesh_Particles.mktscn` 并按下 Play。用 WASD 行走（ Shift 奔跑，空格跳跃 ），按住鼠标右键环视。所有脚本都在 `Assets/Scripts/CSharp` 中。

## 站点

### 表面还是顶点

同一个盒子出现两次。*网格位置*设为*表面*时，粒子按面积均匀分布，所以长边比两端多。设为*顶点*时，只在角上产生。

### 表面法线

*初始速度*使用*表面法线*模式时，粒子会从产生处笔直向外飞：这就是太阳的日冕。兔子的外壳静止不动；*Offset along normal* 让它离石头 12 厘米。

### 动画网格

火焰跟随奔跑者当前姿势的皮肤。它们在独立的 Actor 上，*网格来源*是奔跑者；来源有多个网格时，使用最大的那个。火焰在 GPU 上模拟，行走者的光丝在 CPU 上模拟。

### 用户参数

（ `ElementSwitch.cs` ）。每只兔子播放同一个特效，它公开了 *Rate*、*Size*、*Tint* 和 *Rise*。三只小兔子在检查器中有各自的值，不用任何脚本。**1** 到 **4** 键用 `ParticleSystem.SetFloat`、`SetColor` 和 `SetVector` 把大兔子变成火、冰、毒或奥术之光。

### 化为尘土

（ `VanishingStatue.cs` ）。按 **G** 在雕像表面爆发 9,000 颗沙粒，并把雕像藏在其下；再按 **G** 让它回来。

在任何地方按 **Q**，都会有一层从你自己的动画网格上产生的光环包裹你（ `PlayerAura.cs` ）；它只改变特效的 *Rate*。

## 自己做一个

给带网格的 Actor 添加**粒子效果**并编辑它。在*粒子生成*堆栈中加入*网格位置*，去掉*形状位置*（ 两者中靠后的一个决定位置 ）。要让火焰离开表面，把*初始速度*设为*表面法线*。要从另一个 Actor 发射，在检查器中把它选为*网格来源*，那里也会显示找到的网格名称。

## 资源

天空来自 Prefab Playground。粒子贴图是 Particle Museum 演示中 Kenney 的 Particle Pack，`Arcane.wav`、`Reform.wav` 和 `Aura.wav` 是 Kenney 的音效（ https://kenney.nl ），全部为 CC0。其他声音是为这个演示生成的。
