# 皮肤

同一个头出现两次：左边是普通表面，右边的光会进入皮肤，再从别处出来。

按下 Play 开始飞行。场景用路径追踪渲染，摄像机静止时画面会逐渐变干净。

## 站点

### 并排比较

模型相同，贴图相同，灯光相同。右边阴影的边缘变得柔和并泛红。

### 普通表面

光在照到的地方直接反弹。鼻子和耳朵看起来像上了色的石膏。

### 皮肤

在皮肤下红光传得最远，蓝光几乎不传。对着后面的暖色灯，看看耳朵和鼻翼。

## 在编辑器中试一试

打开右边那个头的材质：*次表面*里有权重、颜色和每种颜色的半径。

## 致谢

头部：Lee Perry-Smith 的 [Infinite, 3D Head Scan](https://ir-ltd.net/)，[CC BY 3.0](https://creativecommons.org/licenses/by/3.0/)。

## 来源

光的传输见 [PBRT: BSSRDF](https://github.com/mmp/pbrt-v4/blob/master/src/pbrt/bssrdf.h)，实测的皮肤数据见[它的介质表](https://github.com/mmp/pbrt-v4/blob/master/src/pbrt/media.cpp)。
