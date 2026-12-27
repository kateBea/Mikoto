# 参考：康奈尔盒

漫反射光传输的经典测试：红墙和绿墙的颜色渗开，天花板上的小灯投下柔和的阴影，而光只有反弹之后才能到达天花板。

一个场景单位是一米；盒子宽 2 米。墙面是纯漫反射（没有镜面反射），反照率和灯的辐射亮度（ 17, 12, 4 ）取自 Bitterli 渲染资源中的 RGB 康奈尔盒。

可以把它当作基准图像（Rendering > Reference Renders）：用路径追踪器渲染 4096 spp 或更多并保存。收敛之后，天花板只由间接光照亮，方块的侧面会染上红色和绿色。

## 来源

[康奈尔盒数据](https://www.graphics.cornell.edu/online/box/data.html)，[Bitterli 渲染资源](https://benedikt-bitterli.me/resources/)。
