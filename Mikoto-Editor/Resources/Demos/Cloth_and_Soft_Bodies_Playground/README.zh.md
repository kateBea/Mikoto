# 布料与软体

风中的五面旗、四块桌布、两块搭在球上的布和两个软球，全部由 Jolt 模拟。

按下 Play，沿着广场飞行。

## 站点

### 旗帜

14 米高的旗杆上挂着 6 乘 4 米的旗帜：西班牙、日本、法国、德国和意大利。只有靠旗杆的接缝被固定，其余部分由广场上的**风区域**带动，阵风从一面旗传到下一面。

### 桌布

象牙色棉布、蓝色亚麻布、珊瑚色方布和柔软的青绿色布。没有东西固定它们：只靠重量和摩擦留在桌上，所以也可能滑落。

### 垂布

同样的棉布两次落在球上，自己形成褶皱。

### 软体

两个充气的球。左边的气压低，会瘪下去；右边的绷得紧，会弹起来。

## 试一试

- 选中 *Plaza wind*，在运行时更改阵风和方向。
- 选中一块布：重量、拉伸、弯曲和阻尼都在检查器里。
- 选中的布上显示的圆点是它的顶点；被固定的点会突出显示。

布料不会与自身碰撞，所以被强风挤到一起的褶皱可能互相穿过。

## 致谢

- 旗帜：[Flagpedia](https://flagpedia.net/download/api)，来自 Wikimedia Commons（ [西班牙](https://commons.wikimedia.org/wiki/File:Flag_of_Spain.svg)、[日本](https://commons.wikimedia.org/wiki/File:Flag_of_Japan.svg)、[法国](https://commons.wikimedia.org/wiki/File:Flag_of_France.svg)、[德国](https://commons.wikimedia.org/wiki/File:Flag_of_Germany.svg)、[意大利](https://commons.wikimedia.org/wiki/File:Flag_of_Italy.svg) ）。
- 布料：Rob Tuytel 的 [Fabric Pattern 07](https://polyhaven.com/a/fabric_pattern_07)，Poly Haven，CC0。
- Jolt 如何构建布料：[SoftBodyCreator.cpp](https://github.com/jrouwe/JoltPhysics/blob/master/Samples/Utils/SoftBodyCreator.cpp)。
