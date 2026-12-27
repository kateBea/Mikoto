# 云与雾

云、薄雾和霾，集中在一个路径追踪的画面里：光在其中散射，就像在空气和水滴中一样。

按下 Play 开始飞行。摄像机静止时画面逐渐变干净。*Try it* 中的 **Renderer** 可以看出光栅化有多接近。

## 站点

### 全景

太阳、布满积云的天空和地面上的霾。三根深色的柱子在空气中投下阴影。

### 地面薄雾

一盒雾，地面处浓，向上逐渐变薄。柱子在其中切出暗色的光束。

### 网格雾

由三维密度网格生成的一团球形雾：`Assets/Volumes/SoftSphere.mktvol`。

### 暴风云

一朵独立的云，比后面的天空更浓。移动它的 Actor，云也会跟着走。

## 在编辑器中试一试

- 选中一朵云或一团雾，点击它的材质：密度、散射和吸收都在那里。多个体积可以共用一个材质。
- 把另一个体积材质拖到该字段上即可替换。
- 风设为零，好让画面稳定下来。给云一点风，就能看到它飘动。

## 来源

- [PBRT：介质](https://pbr-book.org/4ed/Volume_Scattering/Media)、[体积积分器](https://pbr-book.org/4ed/Light_Transport_II_Volume_Rendering/Volume_Scattering_Integrators)、[相位函数](https://pbr-book.org/4ed/Volume_Scattering/Phase_Functions)
- Alex Tardif，[GPU Tracing Participating Media](https://alextardif.com/ParticipatingMedia.html)
