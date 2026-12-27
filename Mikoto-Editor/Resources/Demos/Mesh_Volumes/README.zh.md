# 网格体积

网格形状的烟和雾：三只兔子、壁内含雾的茶壶，还有一个绳结。

按下 Play 开始飞行。展厅用路径追踪渲染，摄像机静止时画面会逐渐变干净。

## 站点

### 柔和

进入的光均匀地射向各个方向，看起来像水汽。密度 0.65。

### 烟

这一只吞掉的光比放行的多，所以是暗的。第二个网格打散了它的密度。

### 琥珀

它吸收蓝光，放过红光，所以厚的部分变成橙色。

### 空心茶壶

雾只在茶壶的壁内，因为模型有壁厚。要看得见，需要十二倍的密度。

### 蓝色绳结

由公式生成的绳结，宽 128 格。兔子和茶壶是 160 格。

## 在编辑器中试一试

选中一个体积并打开它的材质：吸收、散射、密度，以及光的去向（ *各向异性* ）。在 *Cloud authoring* 中，*Closed mesh* 图层指定模型；**Bake cloudscape** 会重新填充它。

## 致谢

- 兔子：[Stanford Computer Graphics Laboratory](https://graphics.stanford.edu/data/3Dscanrep/)。可自由用于研究，也可附上本说明转发；商业使用需要他们的许可。
- 犹他茶壶。绳结和展厅是为这个演示制作的。
- 字体：Rajdhani，SIL Open Font License（ `Assets/Fonts/OFL.txt` ）。
- 参考 Alex Tardif 的 [GPU Tracing Participating Media](https://alextardif.com/ParticipatingMedia.html) 和 [PBRT](https://pbr-book.org/4ed/Volume_Scattering/Media)。
