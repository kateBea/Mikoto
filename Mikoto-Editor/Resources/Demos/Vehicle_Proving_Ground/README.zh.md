# 车辆试验场

一辆电动超跑和九处测试场地，从绕桩到环形跑道。

按下 Play，用 WASD 驾驶。1 到 9 键把你送到各处的起点，Page Up 和 Page Down 也可以。

## 站点

### 中心

所有道路的交汇处，有可以开上去的高台。

### 绕桩

一排桩子。每次都开快一点，直到轮胎先于转向失去能力。

### 起伏路

长长的波浪。高速时，车在每个坡顶都会变轻。

### 环形跑道

高速冲入，踩住油门。太慢的话，车轮会在上升途中脱离路面。

### 赛道

带倾斜弯道的高速赛道：借着倾角，不用刹车就能过弯。

### 螺旋

一条盘旋而上的路。

### 隧道

从桥下穿过，再出来。

### 节奏路段

搓衣板路面和跳台接连不断。找出车轮只碰到顶端的速度。

### 高架桥

横跨整个场地的桥。

## 原理

汽车是带有**车辆**和四个**车轮**的刚体。驾驶时选中它并打开“车辆”部分：发动机曲线、挡位、刹车、弹簧和轮胎抓地力都会立即生效。`ProvingGround.cs` 读取按键、移动摄像机、转动仪表指针，并混合电机与轮胎的声音。

## 致谢

- 汽车：vecarz / heynic 的 [Rimac Nevera R 2025](https://sketchfab.com/3d-models/rimac-nevera-r-2025-wwwvecarzcom-d408d2db07f7432c9e7538406298e712)，[CC BY-NC-SA 4.0](https://creativecommons.org/licenses/by-nc-sa/4.0/)：不得用于商业用途。车轮拆分为胎面、胎侧和轮辋。
- 电机：YCbCr 的 [Generator loop](https://opengameart.org/content/generator-loop)，CC0。
- 轮胎：Tom Haigh 的 [Car tire squeal](https://opengameart.org/content/car-tire-squeal-skid-loop)，循环由 qubodup 制作，[CC BY 3.0](https://creativecommons.org/licenses/by/3.0/)。
- 字体：Rajdhani，SIL Open Font License。
- 参考 Lewa 的[车辆物理](https://www.youtube.com/watch?v=QNQDtLFVQMY)。

详情见 `Assets/ASSET-NOTICES.txt`。
