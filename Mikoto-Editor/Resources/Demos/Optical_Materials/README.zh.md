# 光学材质

一张桌上摆着玻璃、水、钻石、皮肤、牛奶、金属和雾，数值全部来自实测。

按下 Play 开始飞行。桌子约一米宽，摄像机静止时画面逐渐变干净。

## 站点

### 折射

空气、水、冰、石英、玻璃、蓝宝石和钻石，按折光能力排列在格子墙前。每一种还会略微分离颜色。渲染器设置中的 **Spectral path tracing** 可以看到这一点。

### 皮肤、大理石与牛奶

光进入、散射，再从别处离开。前面的薄片厚 2 毫米，从后面照亮，所以能看到透过来的光。

### 粗糙、吸光与薄玻璃

粗糙的表面使后面的东西变模糊。中间的球在途中吸收颜色。右边的薄片太薄，不会折射任何东西。

### 金属

金、铜、银和铝，采用实测的光学常数。光栅化用更简单的公式显示它们。末端的蓝色立方体完全不受光照。

### 内含灯光的雾

一盒雾，里面有一盏小灯。它的玻璃折射率与空气相同，所以你只看得到雾。

### 接触阴影

墙角里的一个方块。视图的*环境光遮蔽*画面显示墙角越靠近边缘越暗。

## 在编辑器中试一试

- 选中一个球并打开它的材质：全都是 OpenPBR Surface。
- 灯、太阳和点光源都有大小。调小它们，阴影会更硬。
- *OpenPBR 导览*单独展示每个参数。

## 来源

PBRT：[玻璃](https://pbr-book.org/4ed/Reflection_Models/Dielectric_BSDF)、[皮肤与牛奶](https://github.com/mmp/pbrt-v4/blob/master/src/pbrt/bssrdf.h)、[光如何扩散](https://github.com/mmp/pbrt-v4/blob/master/src/pbrt/bssrdf.cpp)和[实测数值](https://github.com/mmp/pbrt-v4/blob/master/src/pbrt/media.cpp)。字体：Open Sans，SIL Open Font License。
