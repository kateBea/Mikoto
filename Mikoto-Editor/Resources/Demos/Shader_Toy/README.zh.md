# Shader Toy

一个类似 [ShaderToy](https://www.shadertoy.com) 的游乐场：每次由一个着色器画满整个视图，脚本告诉它时间和鼠标的位置。没有场景，也没有界面，只有画面。

按下 Play。**左右方向键**切换玩具，**R** 重新开始，**空格**停住时间，鼠标左键就是 ShaderToy 的鼠标。运行时修改玩具的文本并保存，马上就能看到变化。

## 站点

### Playground

几行代码画出的三个光环。从这里开始写你自己的。

### Kaleidoscope

平面像纸星一样折叠起来，分形在上面画线。拖动可以旋转。

### Pipes

特鲁谢瓷砖：每个方格里都是同样的两段弧，只是方向不同，连起来就成了没有尽头的管道。

### Marbles

光线穿过的是公式，不是网格，并带有反射和柔和的阴影。拖动可以环顾四周。

### Bulb

曼德尔球，一种三维分形。它是最耗性能的玩具。拖动可以环顾四周。

### Nebula

在完全由噪声构成的气体中飞行。

### Ink

有记忆的玩具。`InkBuffer.slang` 通过 `iChannel0` 读取自己上一帧的画面，让它流动，再写出下一帧；`Ink.slang` 把它显示在纸上。按住鼠标左键来画。

## 写你自己的

1. 打开 `Assets/Shaders/Playground.slang` 修改，或换个名字复制一份。
2. 在包含 `ShaderToy.slang` 的那一行下面写 `mainImage`，和网站上一样。
3. 在场景中选中 *Shader Toy*，把文件加到 *Toys*。

带缓冲区的玩具有第二个文件：`Ink.slang` 有 `InkBuffer.slang`，它包含 `ShaderToyBuffer.slang`，要放进 *Buffers*。`iChannel1` 到 `iChannel3` 的图片也在检查器里选择。

`ToyInputs.slang` 里有 GLSL 的名称，所以大多数着色器可以直接使用。Slang 更严格，有几处需要修改：函数外的常量写成 `static const`，函数外的变量写成 `static`，两个向量用 `all( a == b )` 比较，`precision` 行要删掉。没有立方体贴图、声音、作为纹理的键盘，也没有一个以上的缓冲区。

ShaderToy 上的大多数着色器属于它们的作者，并不是每种许可都允许用在游戏里。拿来用之前，请先看看着色器开头的说明。这里的着色器是为这个演示编写的，使用 Mikoto 的许可。

## 文件

| 文件 | 说明 |
|---|---|
| `ToyInputs.slang` | `iTime`、`iMouse`、`iResolution` 等，以及 GLSL 的名称 |
| `ShaderToy.slang`、`ShaderToyBuffer.slang` | 为画面和缓冲区调用 `mainImage` 的部分 |
| `ShaderToy.cs` | 脚本：把数值交给着色器，并用 `RenderPass` 画出来 |

缓冲区需要 Vulkan 或 Direct3D 12。使用 Direct3D 11 和 OpenGL 时没有 *Ink*，其他玩具的颜色也略有不同，因为那里的画面会经过色调映射。
