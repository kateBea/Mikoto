# 安保室

一面实时监控屏幕墙，以及一个把自己录成视频文件并播放的游戏。

打开 `Scene/Security_Room.mktscn` 并按下 Play。用 WASD 行走（ Shift 奔跑，空格跳跃 ），按住鼠标右键环视。右边的门通向院子，在那里你自己会从摄像机前走过。

| 按键 | 作用 |
| --- | --- |
| **1** 到 **4** | 把该摄像机放到主显示器上 |
| **L** | 改变主显示器的外观：无、LCD、LED 墙、CRT |
| **V** | 开始或停止录制你看到的画面 |
| **P** | 在回放屏幕上播放最近一次录像 |

## 监控屏幕

墙上的每块屏幕都是带有 **Camera capture** 组件（ 检查器中为 *Texture render* ）的四边形：它显示另一个 Actor 的摄像机所看到的画面。四块小屏幕以 720p 每秒绘制 10 张，和真实的监控录像机一样；主显示器每秒 30 张。每张都是整个场景的完整视图，所以开销取决于帧率。

画面的外观由**视频材质**决定，它和视频播放器使用的是同一种资源：`CRT_Monitor.mktmtl` 给小屏幕加上扫描线和弯曲的玻璃，`Main_Monitor.mktmtl` 是平面 LCD，它的 *Mode* 还能把画面变成由房间照亮的印刷海报。`SecurityDesk.cs` 在游戏中用 `CameraCapture.Camera` 和 `CameraCapture.Look` 改变主显示器；这些更改只属于那块屏幕，不会保存。

## 录制

`Recorder.Start( file, frameRate, quality )` 把玩家看到和听到的内容录成 MP4 文件（ H.264 和 AAC ），由 GPU 在游戏运行时编码。`Recorder.Stop()` 完成录制。文件在项目的 `Recordings` 文件夹中，任何视频播放器都能播放。**P** 把最近一次录像交给回放屏幕，它就是一个普通的 `VideoPlayer`。

院子里的红灯每两秒同时闪光和鸣响一次（ `Beacon.cs` ）。播放录像并注意两者：无论录多长，它们始终同步。

录制需要带 H.264 编码器的 GPU。`Recorder.IsSupported` 会告诉你有没有；如果没有，*Try it* 会说明，监控屏幕照常工作。游戏视图自带的录制按钮不用脚本也能生成同样的文件。

## 站点

### 摄像机 4

它对着屏幕墙，包括它自己的屏幕。看到自己的屏幕显示的是上一张画面，所以房间会在里面不断重复。走出门，从摄像机前经过，就能看到你自己。

## 脚本

`SecurityDesk.cs` 处理按键，`SweepCamera.cs` 转动其中两台摄像机，`BackAndForth.cs` 移动警卫和吊车的箱子，`Beacon.cs` 是那盏灯。它们在 `Assets/Scripts/CSharp` 中。
