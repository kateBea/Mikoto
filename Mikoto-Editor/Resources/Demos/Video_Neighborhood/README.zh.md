# 视频小镇

一座有房屋、公寓和露天影院的小镇，十一块屏幕播放视频，各有各的声音，并照亮周围。

按下 Play，用 WASD 行走。**I** 开关双脚贴合台阶的功能。

## 站点

### 第一栋房子

两层楼共五块屏幕：楼下有投影仪和客厅电视，前面坐着观众，厨房里一台，楼上两张书桌各一台。走进去：越靠近声音越大。

### 第二栋房子

一台非常大的电视。地板和墙壁染上它的颜色，因为旁边的灯会读取正在播放的画面。

### 第三栋房子

自带影院，配有投影仪和弧形银幕。

### 公寓

两栋楼，每栋有两套带家具的住房、一座室外楼梯，楼下休息室里有一台电视。

### 露天影院

大银幕前摆着长椅。把菜单中的画质分别设为 *Low* 和 *Ultra* 再来，比较铺路石上的反射。

### 广告牌

街道上方的广告，亮得在白天也能照亮人行道。

## 原理

- 屏幕是材质随视频发光的网格。每块屏幕旁的矩形光源以它作为**发光源**，所以光带有画面的颜色。关闭*材质自发光*则只有一种颜色。
- 十个人沿三条路线行走，在屏幕前停下，并互相避让：路线点在 `VideoTownRoutes.cs` 中，路线和速度在每个人的检查器里。
- 六个花园里飘落的树叶都来自同一个特效 `Assets/Particles/Falling leaves.mktpart`。
- 光亮的地面用**随机屏幕空间反射**（ 渲染器面板 ）反射屏幕。

## 致谢

- Paolo Mercogliano 的 [Low Poly House Interior](https://sketchfab.com/3d-models/low-poly-house-interior-62b1714ef66f4e0d9f42dcd12efb3f52)，[CC BY 4.0](http://creativecommons.org/licenses/by/4.0/)
- Katydid 的 [Modern apartment interior](https://sketchfab.com/3d-models/modern-apartment-interior-400c9069181a4342a7142433dfa3466e)，CC BY 4.0
- assetfactory 的 [Generic white digital Projector](https://sketchfab.com/3d-models/generic-white-digital-projector-0a314ba660ee405db0df4e0c422fcd12)，[Sketchfab Standard](https://sketchfab.com/licenses)
- Sousinho 的 [Basic PC Monitors](https://sketchfab.com/3d-models/basic-pc-monitors-58a2dba70e4f4752962ee98a9d6827be)，CC BY 4.0
- ItsRobin 的 [Retro TV](https://sketchfab.com/3d-models/retro-tv-6805b862171343cba7ba261ff10579f9)，CC BY 4.0
- CN Entertainment 的 [TV](https://sketchfab.com/3d-models/tv-1b7eff20a86b4cc692bc4222ac1ac252)，CC BY 4.0
- nitwit.friends 的 [Xbot multiple animations](https://sketchfab.com/3d-models/xbot-multiple-animations-d96647512d9249b083d70e383944bdbf)，CC BY 4.0
- Kless 的 [Scanned Plants and Grass](https://sketchfab.com/3d-models/scanned-plants-and-grass-free-download-d0fbc8fecfbb40bf9029bc97b6e9e122)，CC BY 4.0
- iGauravRajput 的 [Realistic Vine plants](https://sketchfab.com/3d-models/realistic-vine-plants-3d-model-free-d7a591201b904a66a114ebb9347bc6b8)，CC BY 4.0
- YouniqueĪdeaStudio 的 [Lemon Leaf](https://sketchfab.com/3d-models/lemon-leaf-0ecdce2705c649638c7d4d791899e1bd)，CC BY 4.0
- 天空：Farm Field, pure sky，Poly Haven，CC0。字体：JetBrains Mono，SIL Open Font License。
- 砖和草：`Assets/Textures/Brick_Credits.txt` 和 `Grass_Credits.txt`。录像由项目所有者提供。
- 反射参考 [Frostbite, Stochastic Screen-Space Reflections](https://advances.realtimerendering.com/s2015/Stochastic%20Screen-Space%20Reflections.pptx) 和 [AMD FidelityFX SSSR](https://github.com/GPUOpen-Effects/FidelityFX-SSSR)。
