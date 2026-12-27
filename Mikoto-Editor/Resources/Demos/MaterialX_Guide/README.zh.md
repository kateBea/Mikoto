# MaterialX 指南

带你了解 Mikoto 的 MaterialX 支持：导入 `.mtlx` 文档，MaterialX 的表面模型和节点如何变成 Mikoto 材质，色彩空间、贴图、变体，以及导出回 MaterialX。

## 什么是 MaterialX

[MaterialX](https://materialx.org) 是用节点图描述材质的开放标准，由 Academy Software Foundation 维护，Blender、Houdini、Maya、Unreal 和 USD 工具都在使用。一个 `.mtlx` 文档包含节点图（ 贴图、数学、噪声 ）、表面着色器（ Standard Surface、[OpenPBR](https://academysoftwarefoundation.github.io/OpenPBR/)、glTF PBR、UsdPreviewSurface ），以及使用它们的材质。

Mikoto 把文档翻译成自己的材质图，而不是运行 MaterialX 的着色器。结果是普通的 Mikoto 材质，所以在光栅化、路径追踪器和兼容渲染器中都能使用，也能像其他材质一样打开并编辑它的图。

## 入门

### Mikoto 中的 MaterialX

项目从 `Scene/Start.mktscn` 打开，每个步骤都有一块牌子。

### 导入

在内容浏览器中打开 `Assets/MaterialX`。
- 双击一个 `.mtlx` 卡片，导入该文档。
- 或右键点击空白处，选择**验证 MaterialX 文档**，一次导入文件夹中的所有文档。

导入在后台运行，状态栏显示进度。每个 MaterialX 材质变成 `.mtlx` 旁边的 `<document>_<material>.mktmtl`，`.mtlx` 卡片显示第一个材质的缩略图。如果新文件还没出现，右键 › 刷新。

### 逛逛各站点

双击 `Scene/Validation.mktscn`（ 需要第 1 步的材质 ）。行走时，指南会介绍每个站点。打开渲染器 › 路径追踪，可看到路径追踪下的同样材质。双击任何导入的 `.mktmtl` 打开它的图。导入日志（ 控制台 ）列出所有做了近似的内容。

### 导出与重新导入

右键点击导入的 `.mktmtl`，选择**导出为 MaterialX**：它会把材质写回 `.mtlx`。用任意文本编辑器修改该文件中的颜色，内容浏览器会再次导入它。

按下 Play，用 WASD 行走。

## 导入的工作方式

- **表面着色器**（ Standard Surface、OpenPBR、glTF PBR、UsdPreviewSurface、Disney Principled ）映射到 Mikoto 的 Principled 节点。涂层、织物光泽（ OpenPBR 的 fuzz ）、透射、次表面、薄膜、镜面以及 OpenPBR 的其他波瓣成为材质自身的属性；见下文*波瓣与图层*。
- **每个材质一个着色模型**。如果文档要求多个，透射优先于次表面，次表面优先于涂层，导入日志会列出每个被舍弃的图层。Mikoto 没有对应波瓣的输入（ 如涂层自身的各向异性或法线 ），在文档设置了它们时会记入日志。
- **图案节点**映射到 Mikoto 的节点库（ 数学、向量、混合、条件、贴图、几何 ）。MaterialX 的噪声节点映射到 Mikoto 移植的 MaterialX 自身噪声，所以图案与其他 MaterialX 渲染器一致。
- **节点定义**写在文档中时会变成材质函数（ `<document>_<node>.mfunc` ）。以节点图实现的库节点（ `place2d`、`checkerboard`、`ramp4`、glTF 图像节点等 ）变成文档旁 `MaterialX_Library/` 中的共享函数，每个带类型的定义一个文件（ `ND_ramp4_color3.mfunc` ），使导入的图保持可读。若定义含有函数无法承载的引脚（ 字符串 ），则直接展开到材质中。`hsvtorgb`、`rgbtohsv`、`ramplr` 和 `ramptb` 在库中只用着色语言实现，因此映射到 Mikoto 自己的节点（ HSV to RGB、RGB to HSV、Lerp ）；`hextiledimage` 按普通的重复图像读取。
- **几何空间：** `position` 和 `normal` 遵循其 `space` 输入。对象空间（ MaterialX 的默认值 ）读取 Mikoto 的 Object Position 和 Object Normal 输入，所以 3D 噪声会留在移动的物体上；`model` 空间按对象空间读取，对象空间切线按世界空间读取。
- **统一设置**（ 分形的倍频数、Worley 的样式、`extract` 的索引 ）通过常量节点和图输入解析；只有由图计算出的值会退回默认值，并记入日志。
- **色彩空间**转换为 Mikoto 的线性 Rec.709：sRGB、gamma 2.2/1.8/2.4 的 Rec.709、ACEScg、AP1、Adobe RGB 和 Display P3。sRGB 彩色图像使用采样器的解码；其他曲线和原色会加入图中。
- **参数与变体：** 节点图的输入，以及变体会更改的输入，都变成材质参数。每个变体成为一个材质实例：`<document>_<material>_<variant set>_<variant>.mktmtl`。
- **单位：** OpenPBR 自发光以尼特计（ 1000 尼特 = 强度 1 ），薄膜厚度以微米计（ 转换为纳米 ）。

## 波瓣与图层

Mikoto 的材质模型遵循 [OpenPBR](https://academysoftwarefoundation.github.io/OpenPBR/)。以下波瓣在光栅化和路径追踪器中都会渲染；材质检查器在**波瓣**下显示它们。

- **漫反射粗糙度**（ `base_diffuse_roughness`，Standard Surface 的 `diffuse_roughness` ）：能量守恒的 Oren–Nayar 模型 [EON](https://jcgt.org/published/0014/01/06/)（ Portsmouth、Kutz 和 Hill，2025 ）。0 为 Lambert；1 呈现黏土和石膏那种平淡的粉质外观，而不损失能量。
- **镜面各向异性**（ `specular_roughness_anisotropy`，Standard Surface 的 `specular_anisotropy` 和 `specular_rotation`，glTF 的 `anisotropy_strength` 和 `anisotropy_rotation` ）：高光沿第一套 UV 的切线拉伸，并按旋转值转动。glTF 的强度按材质粗糙度下两个粗糙度之比来匹配。
- **涂层颜色、IOR 与变暗**：涂层给下方染色，按自身折射率反射（ OpenPBR 默认 1.6 ），并因困住的光而使底层变暗（ `coat_darkening`，OpenPBR 中为 1；glTF 清漆为 0 ）。
- **透射体积**（ `transmission_depth`、`transmission_color`、`transmission_scatter` 及其各向异性 ）：颜色是光在内部走过该深度后所剩的部分，内部还会散射。深度为 0 时，颜色只是表面的染色。路径追踪器追踪体积；光栅化按吸收染色。
- **色散**（ OpenPBR 的阿贝数和缩放、Standard Surface 的 `transmission_dispersion`、glTF 的 `dispersion` ）：光谱路径追踪器按波长分离光线（ 由阿贝数得出柯西公式 ）；光栅化和 RGB 路径追踪忽略它。
- **次表面半径**（ `subsurface_radius` 及其缩放 ）：每个通道以场景单位计的平均自由程，`subsurface_color` 作为体积的反照率（ van de Hulst 反演 ）。
- **薄壁**：玻璃变成一层薄壳。Mikoto 的薄壁次表面没有漫透射：它像实心体积一样散射，导入日志会说明。
- **由图驱动的图层：** 涂层、透射、织物光泽（ fuzz ）和薄膜的权重可以来自节点图。它们接入 Principled 节点的 Coat Weight、Transmission、Sheen Weight 和 Thin Film Weight 引脚，逐像素变化；颜色、粗糙度、IOR 和厚度仍是材质属性。变体也可以更改这些权重。
- **Disney Principled** 在两种模型一致之处精确映射（ 镜面量、各向异性的拉伸、四分之一强度的涂层 ）；它的织物光泽和漫反射次表面是近似，并记入日志。

## 图像节点

每个图像采样都保留文档的 `uaddressmode` 和 `vaddressmode`（ periodic、clamp、mirror、constant ）以及 `filtertype`。clamp 和 mirror 停在边缘内侧半个纹素处，constant 在图像外读取黑色（ 而不是节点的 `default` 值，该值会记入日志 ），closest 读取单个纹素，cubic 过滤按线性读取。Sample Texture 节点显示相同的设置。

## 导出

右键点击 `.mktmtl` › **导出为 MaterialX (OpenPBR)** 会在旁边写出 `<material>.mtlx`，是带有其输入图的 OpenPBR 表面；**导出为 MaterialX (Standard Surface)** 则写出 Autodesk Standard Surface。OpenPBR 能承载上述所有波瓣；Standard Surface 没有涂层变暗，且以角度旋转各向异性，所以无法承载的内容会列在日志中。图所调用的材质函数作为 MaterialX 节点定义写入同一文档，因此 8 号站的条纹经过往返仍会保留。

- **体积：** 玻璃的衰减颜色、距离和散射导出为 `transmission_color`、`transmission_depth` 和 `transmission_scatter`；没有体积时，给 Mikoto 玻璃染色的基础颜色成为透射色。次表面把平均自由程导出为半径和缩放。
- **Alpha 遮罩：** MaterialX 没有截断值，所以遮罩材质把不透明度写成 `ifgreatereq( alpha, cutoff, 1, 0 )`。导入器能识别这种写法，并读回为遮罩。
- **图层权重**由图驱动时，会作为权重的图输入导出。

**验证 MaterialX 文档**会对一个文件夹做完整的往返。它导入每个 `.mtlx`，把每个结果导出到 `materialx-validation/`，用 MaterialX 的库检查导出的文档，并把所有近似之处写入 `materialx-validation.txt`。要查看往返结果，请在 `materialx-validation/` 中再运行一次，然后打开 `Scene/Round_Trip.mktscn`：每个底座下方是导入的球，上方是往返后的球。

## 目前的限制

- 每个材质一个着色模型：透射、次表面和涂层不能叠加。
- 只有图层权重能接受图；由图给出的涂层颜色、薄膜厚度或体积深度会保持默认值（ 记入日志 ）。
- 没有涂层各向异性和涂层法线，薄壁次表面是实心体积。各向异性沿第一套 UV 的切线，因此 OpenPBR 的 `geometry_tangent` 会记入日志。
- 头发（ Chiang ）和无光照表面着色器不会导入；它们的材质保持 Principled 默认值（ 记入日志 ）。
- 只导出表面材质；体积着色器（ `volumematerial` ）在 Mikoto 中没有对应物。

## 用真实文档测试

`Assets/MaterialX_External` 存放供**验证 MaterialX 文档**使用的真实数据集：physicallybased.info 的 122 种实测材质（ OpenPBR ）、MaterialX 自带的示例文档，以及一个用于 [AMD 的 MaterialX 库](https://matlib.gpuopen.com)资源包的 `GPUOpen` 文件夹。在其中一个文件夹的空白处右键，选择**验证 MaterialX 文档**；报告 `materialx-validation.txt` 列出所有近似之处。它的 README 说明各数据集的来源。

## 站点

### 表面模型

( `Surface_Models.mtlx` )

MaterialX 用多种着色模型描述表面。Mikoto 把 Standard Surface、OpenPBR、glTF PBR、UsdPreviewSurface 和 Disney Principled 导入到自己的 Principled 节点，所以无论文件用哪种模型，同样的外观渲染结果都一样：请沿每一列比较。

**Standard Surface**

- **Standard Surface red plastic**：红色，有光泽。
- **Standard Surface gold**：黄金金属。
- **Standard Surface glass**：透明玻璃（ 电介质 ）。
- **Standard Surface car paint**：锐利清漆下的深蓝色。

**OpenPBR**

- **OpenPBR red plastic**：与同列的 Standard Surface 球看起来一样。
- **OpenPBR gold**：与同列的 Standard Surface 球看起来一样。
- **OpenPBR glass**：与同列的 Standard Surface 球看起来一样。
- **OpenPBR car paint**：与同列的 Standard Surface 球看起来一样。

**glTF PBR**

- **glTF PBR red plastic**：与同列的 Standard Surface 球看起来一样。
- **glTF PBR gold**：与同列的 Standard Surface 球看起来一样。
- **glTF PBR glass**：与同列的 Standard Surface 球看起来一样。
- **glTF PBR car paint**：与同列的 Standard Surface 球看起来一样。

**UsdPreviewSurface**

- **UsdPreviewSurface red plastic**：与同列的 Standard Surface 球看起来一样。
- **UsdPreviewSurface gold**：与同列的 Standard Surface 球看起来一样。
- **UsdPreviewSurface glass ( opacity )**：UsdPreviewSurface 没有透射，所以这是一个 Alpha 混合的球。
- **UsdPreviewSurface car paint**：与同列的 Standard Surface 球看起来一样。

**Disney Principled**

- **Disney Principled red plastic**：与同列的 Standard Surface 球看起来一样。
- **Disney Principled gold**：与同列的 Standard Surface 球看起来一样。
- **Disney Principled glass**：与同列的 Standard Surface 球看起来一样。
- **Disney Principled car paint**：涂层比同列的更淡：Disney 的清漆只有四分之一强度。

### OpenPBR 波瓣

( `OpenPBR_Lobes.mtlx` )

OpenPBR 用图层（ 波瓣 ）构建表面。第二排加入 OpenPBR 的其他波瓣：粗糙漫反射、各向异性、涂层颜色、IOR 和变暗、体积、色散以及次表面半径。请把每个球与标签上写明的球比较。

**基础波瓣**

- **Plain base ( reference )**：灰色的粗糙电介质。
- **Metal**：抛光的黄金。
- **Transmission**：带绿色的玻璃。
- **Subsurface**：柔和如蜡的肤色。
- **Coat**：光亮涂层下的红色。
- **Fuzz ( sheen )**：天鹅绒：深红色上有柔和的边缘光。
- **Thin film 0.5 um**：深色底上的肥皂泡色彩。
- **Emission 1000 nits**：以强度 1 发出橙光。

**其他波瓣**

- **Diffuse roughness 1 vs Plain**：比 Plain 更平、更像粉笔：粗糙漫反射（ EON ）使朝向太阳的边缘更亮，明暗交界处更暗。
- **Anisotropy 0.9 vs Metal**：Metal 的高光是圆的，这里沿 UV 方向拉长。
- **Blue coat color vs Coat**：透过蓝色涂层看到的白色：涂层给下方染色。
- **Coat IOR 2.5 vs Coat**：涂层反射比 Coat 更亮，下面的红色更暗（ 涂层变暗 ）。
- **Transmission depth + scatter vs Glass**：路径追踪器：厚处呈绿色乳浊，薄边较清澈。光栅化只做染色。
- **Dispersion vs Glass**：光谱路径追踪器：边缘有彩虹条纹。光栅化和 RGB 路径追踪：普通玻璃。
- **Subsurface radius red vs Subsurface**：路径追踪器：红光比 Subsurface 渗得更远，绿光和蓝光留在表面附近。
- **Thin walled vs Subsurface**：与 Subsurface 一样是实心的：Mikoto 没有薄壳的漫透射（ 记入日志 ）。
- **Coat IOR 2.5, darkening 0**：涂层与 Coat IOR 2.5 相同，底层与 Coat 一样亮：关闭了变暗。

### 每个材质一个着色模型

( `Shading_Models.mtlx` )

Mikoto 材质只有一个着色模型。当文件要求多个时，透射优先于次表面，次表面优先于涂层。织物光泽可与任何模型组合。

- **Coat only ( reference )**：光亮涂层下的红色。
- **Subsurface + coat**：次表面胜出：不绘制涂层，导入日志会列出它。
- **Transmission + subsurface + coat**：透射胜出：普通玻璃；日志列出被舍弃的次表面和涂层。
- **Transmission + sheen**：带粉色织物光泽边缘的玻璃：它可与任何模型配合。

### 由图驱动的波瓣

( `Graph_Lobes.mtlx` )

图可以决定表面有多少涂层、透射、织物光泽和薄膜：即 Principled 的权重引脚。它们的颜色、粗糙度、IOR 和厚度仍是材质属性，所以由图给出的厚度会记入日志并保持恒定。

- **Coat = 1 ( reference )**：光亮的涂层。
- **Coat from noise**：涂层以柔和的斑块时有时无。
- **Transmission from noise**：斑块状的玻璃，其间是不透明的白色。
- **Sheen from noise**：粉色的织物光泽边缘只在斑块处出现。
- **Thin film thickness from noise**：只有一种肥皂泡颜色：厚度仍是常量（ 记入日志 ）；只有权重接受图。
- **Thin film weight from noise**：深色底上斑块状的肥皂泡色彩。
- **Base color from noise**：红黄相间的斑块：基础颜色、粗糙度、金属度、自发光和法线都能接受图。

### 色彩空间

( `Color_Spaces.mtlx` )

颜色在导入时从各自的色彩空间转换为 Mikoto 的线性 Rec.709。Authored：同一种橙色，用各个空间书写。Reference：同样的橙色，用 lin_rec709 书写。No conversion：把书写的数值直接当作线性读取。未知空间保持原样并记入日志。

**Authored**

- **srgb_texture**：与中间一排相同的橙色：导入时已转换。
- **g22_rec709**：与中间一排相同的橙色：导入时已转换。
- **rec709_display**：与中间一排相同的橙色：导入时已转换。
- **acescg**：与中间一排相同的橙色：导入时已转换。
- **g22_ap1**：与中间一排相同的橙色：导入时已转换。
- **adobergb**：与中间一排相同的橙色：导入时已转换。
- **lin_displayp3**：与中间一排相同的橙色：导入时已转换。
- **srgb_displayp3**：与中间一排相同的橙色：导入时已转换。
- **srgb_texture from its node graph**：同样的橙色：常量继承其节点图的色彩空间。
- **studio_log ( unknown )**：未知的色彩空间保持原样（ 记入日志 ）：与 No conversion 球一致。

**Reference**

- **lin_rec709 reference**：参考橙色，用 lin_rec709 书写。
- **lin_rec709 reference**：参考橙色，用 lin_rec709 书写。
- **lin_rec709 reference**：参考橙色，用 lin_rec709 书写。
- **lin_rec709 reference**：参考橙色，用 lin_rec709 书写。
- **lin_rec709 reference**：参考橙色，用 lin_rec709 书写。
- **lin_rec709 reference**：参考橙色，用 lin_rec709 书写。
- **lin_rec709 reference**：参考橙色，用 lin_rec709 书写。
- **lin_rec709 reference**：参考橙色，用 lin_rec709 书写。
- **lin_rec709 reference**：参考橙色，用 lin_rec709 书写。

**No conversion**

- **no conversion**：同样的数值不做转换：忽略色彩空间就会得到这种结果。
- **no conversion**：同样的数值不做转换：忽略色彩空间就会得到这种结果。
- **no conversion**：同样的数值不做转换：忽略色彩空间就会得到这种结果。
- **no conversion**：同样的数值不做转换：忽略色彩空间就会得到这种结果。
- **no conversion**：同样的数值不做转换：忽略色彩空间就会得到这种结果。
- **no conversion**：同样的数值不做转换：忽略色彩空间就会得到这种结果。
- **no conversion**：同样的数值不做转换：忽略色彩空间就会得到这种结果。
- **no conversion**：同样的数值不做转换：忽略色彩空间就会得到这种结果。
- **no conversion**：同样的数值，不做转换。
- **no conversion**：同样的数值，不做转换。

### 图像

( `Images.mtlx` )

图像节点变成贴图采样。彩色图像从其色彩空间转换；数据图像按线性读取。每个采样保留其寻址模式（ periodic、clamp、mirror、constant ）和 closest 过滤。

**彩色图像**

- **srgb_texture ( reference )**：与绘制时一致的色卡：灰阶和饱和色块。
- **raw**：更亮、更淡：raw 把文件当作线性数据读取。
- **g22_rec709**：几乎与 srgb_texture 相同：图中有一条 2.2 曲线。
- **adobergb**：色块更饱和：Adobe RGB 的原色更宽广。

**其他图像**

- **3x tiling, clamp address**：色卡只在一角出现一次，边缘纹素拉伸到其余部分。
- **3x tiling, mirror address**：重复 3x3，隔一个翻转一次，所以拼接处没有接缝。
- **3x tiling, constant address**：色卡只在一角出现一次，其余为黑色。
- **40x tiling, closest filter**：清晰的像素化色块：每次采样读取一个纹素。
- **Roughness image**：清晰与模糊条纹交替的黄金。
- **Normal map**：一片圆形凸起的网格，从太阳一侧照亮。
- **camera_log ( unknown )**：像 raw 一样按线性数据读取：未知色彩空间会记入日志。

### 噪声节点

( `Noise.mtlx` )

MaterialX 的噪声节点导入到 Mikoto 移植的 MaterialX 自身噪声，所以图案与其他 MaterialX 渲染器一致。来自常量或图输入的倍频数会被解析；只有计算得出的才按 3 读取。

- **noise2d ( UV x 8 )**：沿 UV 分布的柔和斑块。
- **noise3d**：柔和的 3D 斑块，在整个球面上连续。
- **fractal3d 5 octaves**：细节丰富，像云。
- **cellnoise3d**：边缘分明的纯色块，每个单元一个随机值。
- **worleynoise3d distance**：到最近单元点的距离：中心暗，边界亮。
- **worleynoise3d solid**：不规则的纯色单元。
- **fractal3d, octaves from a graph input**：细节不少于 5 倍频的球：倍频数 7 来自图的 'detail' 输入，并已解析。

### 节点定义

( `Functions.mtlx` )

文件自己定义的节点（ stripes ）变成材质函数 Functions_stripes.mfunc。带有图的库节点（ checkerboard、ramp4 ）变成 MaterialX_Library/ 中的共享函数。hsvtorgb、rgbtohsv、ramplr 和 ramptb 映射到 Mikoto 自己的节点。

- **stripes ( own definition )**：红白条带。打开材质：它的图调用 Functions_stripes.mfunc。
- **stripes again, other inputs**：同一函数、不同输入得到的更细的蓝黄条带。
- **checkerboard ( library )**：UV 棋盘格。它的图调用 MaterialX_Library/ND_checkerboard_color3.mfunc，由文件夹中的所有文档共用。
- **ramp4 ( library )**：在 UV 上的四角渐变，来自 MaterialX_Library/ND_ramp4_color3.mfunc。
- **hsvtorgb ( native node )**：浅蓝色（ 色相 0.6，饱和度 0.8，明度 0.9 ）：Mikoto 的 HSV to RGB 节点。
- **ramplr ( native nodes )**：沿 U 方向由橙到蓝：对限制范围后的 U 坐标做 lerp。
- **surface_unlit ( unsupported )**：单调的灰白色：不支持 surface_unlit，所以材质保持默认值（ 记入日志 ）。

### 变体与参数

( `Variants.mtlx` )

节点图的输入，以及变体会更改的输入，都变成材质参数。'Finish' 的每个变体成为 Paint 的一个材质实例。选中一个球，在检查器中查看它的参数。

- **Paint ( parent )**：带斑点的红色。它的参数（ tint、grain、specular_roughness ）显示在检查器中。
- **Finish: Cobalt**：带斑点的蓝色：覆盖了 tint 的 Paint 实例。
- **Finish: Rough**：带斑点的红色，哑光且更细：覆盖了粗糙度和颗粒。
- **Finish: Lacquered**：光亮涂层下带斑点的绿色：涂层是图层权重，所以变体可以打开它。

### 单位与 Alpha

( `Units_and_Alpha.mtlx` )

OpenPBR 以尼特计量自发光，以微米计量薄膜；Mikoto 两者都会转换，所以每一对都一致。glTF 的 Alpha 模式和不透明度变成遮罩或混合材质。

**单位**

- **Standard Surface emission 1**：发出橙光。
- **OpenPBR 1000 nits**：与左边的一样亮：1000 尼特即强度 1。
- **Standard Surface thin film 500 nm**：肥皂泡色彩。
- **OpenPBR thin film 0.5 um**：与左边的颜色相同：0.5 um 即 500 nm。

**Alpha**

- **glTF alpha mask**：边缘分明的圆孔：截断值 0.5 的 Alpha 遮罩。导出时变成 ifgreatereq( alpha, 0.5, 1, 0 )，再导入时又成为遮罩。
- **glTF alpha blend 0.4**：半透明的蓝色。
- **Standard Surface opacity 0.5**：半透明的橙色（ 混合 ）。
- **USD specular workflow**：带白色高光的绿色塑料：镜面工作流按金属度-粗糙度读取（ 记入日志 ）。

### 重新导入

( `Reimport_Test.mtlx` )

在文本编辑器中打开 Reimport_Test.mtlx，修改 base_color 并保存。内容浏览器会察觉并再次导入；样本换上新颜色。

- **Reimport_Test**：在 Reimport_Test.mtlx 中修改颜色并保存：球随之变化。

`Assets/MaterialX/textures` 中的贴图（ 色卡、粗糙度条纹、法线凸起、Alpha 镂空 ）是为本项目生成的。
