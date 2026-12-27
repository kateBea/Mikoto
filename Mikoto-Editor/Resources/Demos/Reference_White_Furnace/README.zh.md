# 参考：白炉测试

标准的能量测试。十二个白球（所有颜色都为 1）漂浮在一个封闭的盒子里，盒壁发出辐射亮度 1，不反射任何光。按照物理，每个球恰好返回它接收的光，所以在正确的渲染器中，它会消失在均匀的背景里。

- 比背景暗：材质损失了能量（单次散射的微表面会丢失在小面之间反弹的光；粗糙表面最明显）。
- 比背景亮：材质凭空产生了能量。

每种 OpenPBR 波瓣组合一个球。上排从左起：漫反射、粗糙漫反射（EON）、有光泽的电介质、粗糙金属、光滑金属、带涂层的漫反射。下排：带涂层的金属、绒毛、玻璃、粗糙玻璃、薄壁玻璃、薄膜。使用 64 次反弹的路径追踪；调整曝光，让墙面呈中灰，再看累积后的图像。

OpenPBR 的能量补偿使每个球与背景的差异保持在百分之几以内；带涂层和薄膜的球在掠射角处可能隐约可见，参考实现也是如此。

项目自带基准图像：References/Reference_White_Furnace.exr（1280 x 720）是解析解，每个像素的辐射亮度都是 1。在 Rendering > Reference Renders 中设为 1280 x 720，Start render 用它衡量路径追踪器，Compare raster 衡量光栅化；FLIP 的误差图显示哪个球增加或损失了能量。

## 来源

[OpenPBR](https://academysoftwarefoundation.github.io/OpenPBR/)，[Adobe openpbr-bsdf](https://github.com/adobe/openpbr-bsdf)。
