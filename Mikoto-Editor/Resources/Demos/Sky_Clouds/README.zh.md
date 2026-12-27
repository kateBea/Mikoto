# 天空之云

晴好天气：一层积云，高度 1.2 到 3 公里，一直延伸到地平线。

按下 Play，抬头看。云随风飘动，影子掠过地面。

## 站点

### 朝向太阳

水滴把大部分光直接送往前方，所以太阳前面的云边会发亮。

### 背对太阳

同样的云，光从正面照来：顶部洁白，底部灰暗。

### 云层之上

从 4 公里高处看。平坦的底部和圆润的顶部，来自每种云各自的一条高度曲线。

## 原理

没有任何烘焙。视线每前进一步，都向天气图查询有多少云、是哪一种，由高度曲线给出形状，再用噪声侵蚀边缘。**渲染器 > 体积云**可以逐项关闭光照的各个部分来比较。

## 来源

- A. Schneider，[Nubis Cubed](https://advances.realtimerendering.com/s2023/Nubis%20Cubed%20(Advances%202023).pdf)，SIGGRAPH 2023
- A. Schneider，[The Real-Time Volumetric Cloudscapes of Horizon Zero Dawn](https://www.guerrilla-games.com/read/the-real-time-volumetric-cloudscapes-of-horizon-zero-dawn)，2015
- J. Jendersie、E. d'Eon，[An Approximate Mie Scattering Function for Fog and Cloud Rendering](https://research.nvidia.com/labs/rtr/approximate-mie)，2023
