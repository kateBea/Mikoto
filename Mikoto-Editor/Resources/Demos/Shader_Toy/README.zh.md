# Shader Toy

一个类似 [ShaderToy](https://www.shadertoy.com) 的游乐场：每次由一个着色器画满整个视图，脚本告诉它时间和鼠标的位置。没有场景，也没有界面，只有画面。

按下 Play。**左右方向键**切换玩具，**R** 重新开始，**空格**停住时间，鼠标左键就是 ShaderToy 的鼠标。运行时修改玩具的文本并保存，马上就能看到变化。

## 站点

### Playground

几行代码画出的三个光环。从这里开始写你自己的。

### Kaleidoscope

平面像纸星一样折叠起来，分形在上面画线。拖动可以旋转。

### Pipes

特鲁谢瓷砖：每个方格里都是同样的两段弧，只是方向不同，连起来就成了没有尽头的管道。拖动可以移动它们。

### Marbles

光线穿过的是公式，不是网格，并带有反射和柔和的阴影。拖动可以环顾四周。

### Bulb

曼德尔球，一种三维分形。拖动可以环顾四周。

### Nebula

在完全由噪声构成的气体中飞行。拖动可以环顾四周。

### Ink

有记忆的玩具。`InkBuffer.slang` 通过 `iChannel0` 读取自己上一帧的画面，让它流动，再写出下一帧；`Ink.slang` 把它显示在纸上。按住鼠标左键来画。

### Julia、Mandelbrot 和 Newton

三个平面分形。在前两个里，每个像素都按同一条规则跳来跳去，颜色表示它多快逃走；*Mandelbrot* 会放大 14,000 倍，再缩回来。*Newton* 从每个像素出发解一个有五个答案的方程，每个答案有自己的颜色。拖动时，*Julia* 和 *Newton* 的规则会改变，*Mandelbrot* 的画面会移动。

### Menger、Pearls 和 Coral

三个空间分形。*Menger* 飞过一个一再被挖去中心的立方体。在 *Pearls* 里，空间不断折叠、翻转，直到球填满球与球之间的空隙。*Coral* 是四维朱利亚集合的一个切面。拖动可以环顾四周。

### Tree

一根树干，末端又是两棵同样的树，更小，也转了方向。拖动可以张开树枝。

### Laser、Room、Gem、Balls、Lantern 和 Ruins

不用引擎自带的，而是自己写的路径追踪：每一帧让每个像素跟随一两条光线，所有帧合起来就是画面。开始时有噪点，看得越久越干净；拖动会重新开始。

*Laser* 让白光穿过棱镜，每种颜色弯折的程度不同。*Room* 是只有一盏灯的盒子，墙壁互相染色。*Gem* 是有火彩的切割宝石，*Balls* 是镜头后的一片球，*Lantern* 把彩色的光投进雾里，*Ruins* 是夕阳中的分形。拖动可以环顾四周；在 *Laser* 中，左右拖动会转动第一个棱镜。

### Flatland、Mirrors、Cradle 和 Bubbles

会动的光线追踪。*Flatland* 是平面世界里的光，鼠标左键就是其中的一盏灯。*Mirrors* 是最多把光线反射三十次的盒子，*Cradle* 是牛顿摆，*Bubbles* 的颜色来自薄薄的膜。拖动可以环顾四周。

### Lava、Tunnel、Fire 和 Glass

蜡会融在一起的熔岩灯、霓虹隧道、火焰和彩色玻璃窗。按住鼠标左键：灯里会多一团蜡，火会被吹动，窗后的太阳会移动。

### Aurora、Ocean 和 Rain

湖上的极光、傍晚的海，还有街边一扇淋湿的窗，每滴水都是一个小透镜。拖动可以环顾四周，用左键可以擦窗。

### City、Planet 和 BlackHole

飞越夜晚的城市；一颗有海洋、云层和夜间灯光的行星；还有一个弯曲光线的黑洞，它背后的圆盘会出现在上方。拖动可以环顾四周。

### Life、Turing 和 Ripples

三个像 *Ink* 一样记得上一帧画面的玩具：康威的*生命游戏*、让豹子长出斑点的两种物质，以及能看见卵石的池塘。按住左键可以种下细胞、滴入物质、触碰水面。

## 写你自己的

1. 打开 `Assets/Shaders/Playground.slang` 修改，或换个名字复制一份。
2. 在包含 `ShaderToy.slang` 的那一行下面写 `mainImage`，和网站上一样。
3. 在场景中选中 *Shader Toy*，把文件名加到 *Toys*。

带缓冲区的玩具有第二个文件：`Ink.slang` 有 `InkBuffer.slang`，它包含 `ShaderToyBuffer.slang`，名字还要写进 *WithBuffer*。`iChannel1` 到 `iChannel3` 的图片也在检查器里选择。

`iDrag` 是网站上没有的：它表示玩具开始以来鼠标拖动了多远。`iMouse` 会跳到点击的位置；用 `iDrag`，视角会从上次停下的地方继续。

`ToyInputs.slang` 里有 GLSL 的名称，所以大多数着色器可以直接使用。Slang 更严格，有几处需要修改：函数外的常量写成 `static const`，函数外的变量写成 `static`，两个向量用 `all( a == b )` 比较，`precision` 行要删掉。没有立方体贴图、声音、作为纹理的键盘，也没有一个以上的缓冲区。

ShaderToy 上的大多数着色器属于它们的作者，并不是每种许可都允许用在游戏里。拿来用之前，请先看看着色器开头的说明。这里的着色器是为这个演示编写的，使用 Mikoto 的许可。

## 文件

| 文件 | 说明 |
|---|---|
| `ToyInputs.slang` | `iTime`、`iMouse`、`iResolution` 等，以及 GLSL 的名称 |
| `ShaderToy.slang`、`ShaderToyBuffer.slang` | 为画面和缓冲区调用 `mainImage` 的部分 |
| `ShaderToy.cs` | 脚本：把数值交给着色器，并用 `RenderPass` 画出来 |

缓冲区需要 Vulkan 或 Direct3D 12。使用 Direct3D 11 和 OpenGL 时没有带缓冲区的玩具，其他玩具的颜色也略有不同，因为那里的画面会经过色调映射。
