# 动画乐园

1920 x 1080 的光栅化演示，使用日光 HDR 天空盒和与之匹配的基于图像的光照。从世界选择器打开，按下 Play，然后点击游戏视图。

WASD 相对轨道摄像机移动。在获得焦点的 Game 画面上按住鼠标右键拖动可环绕，滚轮缩放。移动时按住 Shift 会交叉淡化到奔跑，松开则淡化回行走。空格触发 Jump 剪辑和物理跳跃，I 切换足部 IK，R 重置玩家。

角色使用 Jolt 的虚拟角色控制器处理碰撞、台阶、斜坡和跳跃。Ozz 在混合后的动画姿势之后施加两骨约束。足部脚本探测静态碰撞几何体，并在摆腿和腾空时淡出约束。它把脚踝和脚跟的支撑与 Actor 的支撑比较，只应用地形带来的偏移。在平地上动画不变。在不平的地面上，膝盖使用稳定的前向提示，双脚跟随采样到的方向；一个单独的视觉子级提供够到较低台阶所需的小幅骨盆偏移。碰撞胶囊体跟随物理。待机、行走和奔跑是定时的剪辑交叉淡化；角色实验室用动画图和混合空间展示同样的内容。

展品包括：绑定到移动目标的绑定目标（`LookAt` 和 `RightHand`），自动从待机到行走再到奔跑的动画图（`Assets/Animation/Idle Walk Run.mktanimgraph`），独立的待机与悬浮播放，多网格蒙皮，以及手工制作的跳跃剪辑。Deadpool 用全部蒙皮网格播放导入的 `ymca` 舞蹈，Miss Galaxy 循环播放导入的 `walking` 剪辑。

地面、台阶和坡道使用 Surface 材质的程序化棋盘格。格子大小和偏移使用世界单位，所以缩放过的盒子也保持一致的方格。打开地面或楼梯的材质，可以编辑颜色、格子大小、偏移或启用复选框。

演示本地的 glTF 文件添加了归一化父节点，并引用共享预制体的原始缓冲和贴图。源资源及其许可证仍在 Prefabs 中；没有复制任何大型网格缓冲。角色及其材质位于各演示共用的 Shared 文件夹。要把这个演示移到别处，需要同时带上 Shared 以及编辑器的 Prefabs 和 Previews 文件夹。

## 站点

### 楼梯与足部 IK

走上台阶，再沿坡道下来。I 切换两骨足部 IK。棋盘格的大小在世界空间中保持不变。

### 不平的地面

在低矮的方块间比较脚的落点。摆动的脚会逐渐脱离约束。

### 瞄准 IK

绑定的 LookAt 目标跟随青绿色的靶子。待机剪辑在其下继续播放。

### 两骨伸手

绑定的 RightHand 目标跟随靶子；肩和肘弯曲去够它。

### 控制器与交叉淡化

待机、行走和奔跑按退出时间过渡循环，交叉淡化 0.35 秒。在动画图中打开这个动画控制器。

### 导入的待机与悬浮

两个独立的动画控制器共用一个模型，各自播放不同的导入剪辑。

### 共享蒙皮

Deadpool 的 YMCA 舞蹈驱动多个蒙皮网格。

### 行走循环

Miss Galaxy 以原始蒙皮和材质循环播放导入的行走动画。

### 手工制作的跳跃

这件展品循环播放手工制作的跳跃剪辑。按空格会让玩家混合到跳跃姿势。

## 资源致谢

- Xbot: {"author":"nitwit.friends (https://sketchfab.com/nitwit.friends)","license":"CC-BY-4.0 (http://creativecommons.org/licenses/by/4.0/)","source":"https://sketchfab.com/3d-models/xbot-multiple-animations-d96647512d9249b083d70e383944bdbf","title":"Xbot multiple animations"}
- Bee: {"author":"Jakob Henerey (https://sketchfab.com/hellonintendo8)","license":"CC-BY-4.0 (http://creativecommons.org/licenses/by/4.0/)","source":"https://sketchfab.com/3d-models/bee-d4683f98637745f1a989bb013215c8de","title":"Bee"}
- Deadpool: {"author":"nitwit.friends (https://sketchfab.com/nitwit.friends)","license":"CC-BY-4.0 (http://creativecommons.org/licenses/by/4.0/)","source":"https://sketchfab.com/3d-models/deadpool-dancing-0257cc47a19f46cd9f1e7dbf61b18dd7","title":"Deadpool Dancing"}
- MissGalaxy: {"author":"Donte_Loves_Art (https://sketchfab.com/Donte_Loves_Art)","license":"CC-BY-4.0 (http://creativecommons.org/licenses/by/4.0/)","source":"https://sketchfab.com/3d-models/miss-galaxy-32ca79bf7c4043dcbc36d28b22436303","title":"Miss Galaxy"}

nitwit.friends 的 Xbot multiple animations，CC BY 4.0： https://sketchfab.com/3d-models/xbot-multiple-animations-d96647512d9249b083d70e383944bdbf

glTF 导入器保留剪辑名称（`Idle`、`Walking`、`Running`、`Jump`）。仅供玩家使用的 `PlayerXbot.gltf` 用一条 372 字节的覆盖轨道去掉 Jump 中髋部的上升，同时保留下蹲和落地动作。实际跳跃高度由物理提供。展品角色保持原始动画。

棋盘格的投影跟随几何表面法线，所以平坦踏面上的格子高度边界不会产生斑点。远处的格子仍保留解析过滤。
