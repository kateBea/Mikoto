# MaterialX 画廊

在 Mikoto 的材质图中使用 MaterialX 的噪声库，还有一个材质函数和若干材质实例。Assets/Materials 中的每个材质都是图：双击即可打开编辑器和生成的代码。

## 站点

### Perlin 噪声

左：3D Perlin 经过陡峭的颜色渐变，形成大理石纹理。右：同一节点的 2D 模式（ 像 MaterialX 的 texcoord 噪声那样读取 Position.xy ）：沿 z 方向拉成条纹。

Perlin 的值分布在零附近，所以两者都经过 Remap01，即从图中调用的材质函数（ Remap01.mfunc ）。

### 分形噪声

六个八度的 Perlin，每个的频率加倍（ lacunarity 2 ）、振幅减半（ diminish 0.5 ），再映射成岩石的颜色。

八度数是节点设置；lacunarity 和 diminish 是引脚，可以由其他节点驱动。

### 单元噪声

每个单位格一个随机值，不做插值：阶梯状的颜色渐变把它变成四种瓷砖的马赛克。

单元噪声本来就在 [ 0, 1 ) 内，所以跳过重映射。

### Worley 噪声

左：到最近特征点的距离（ F1 ）同时驱动基础颜色和自发光渐变：发光的裂缝。右：实心单元，用每个单元的随机值代替距离（ 节点设置 ）。

Distances 输出还带有 F2 和 F3。

### 参数与实例

Noise_Master 把 Tint A、Tint B、Scale 和 Roughness 作为参数公开。四个球是实例：每个文件只保存父材质和它覆盖的值，类似 MaterialX 的变体（ 变体会导入为实例 ）。

编辑 Noise_Master，所有实例都会跟着变；也可以在检查器中修改某个实例的值，而不动图。

Remap01.mfunc 是 Perlin 图和分形图使用的材质函数（ 把零附近的噪声映射到 [ 0, 1 ] ）。

## 操作

按下 Play 并点击 Game。WASD 相对摄像机行走，Shift 奔跑，空格跳跃，右键环视，滚轮缩放，R 重置。
