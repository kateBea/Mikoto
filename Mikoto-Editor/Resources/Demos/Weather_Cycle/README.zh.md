# 天气

一条街、一片田野和一个湖，以及各种天气：积成水洼的雨、盖住屋顶的雪、雾，还有跟在闪电后面的雷声。

按下 Play，用 WASD 从街道走到湖边。在 *Try it* 中选择 *Weather*，或让它自己变化。

## 站点

### 街道

选择 *Downpour* 并等待。先是地面变暗，然后低洼处积起水洼，雨滴在上面激起圆圈。换成 *Clear* 后又会变干，水洼最后消失。天黑时路灯会亮。

### 屋顶下

这里不下雨，地面保持干燥：引擎从上方观察场景，知道哪里被遮住。水滴从屋檐边缘落下。

### 田野

在 *Snow* 中看看草和树：雪落在朝上的面上，背面没有。风吹弯草，也带走雨和雪。

### 湖

雨在水面画出圆圈。在 *Thunderstorm* 中，从闪光数到雷声：三秒就是一公里，和户外一样。

## 原理

- 整个世界由一个 **Weather** 组件保存状态：每小时雨量（ 毫米 ）、温度、能见距离和闪电。低于 0 °C 时下雪。再加一个带盒子的组件，就能让山谷或房间有自己的天气。
- `WeatherCycle.cs` 用十个预设之一和一段时间调用 `Weather.TransitionTo`。
- 地面会自动跟着变化。组件上的 *Ground speed* 决定快慢：这里一小时在 15 秒内过去。
- 脚本可以查询任何地方的天气：`Weather.IsSheltered`、`GetWetnessAt`、`GetSecondsToThunder`。

## 致谢

树和草：`../Shared/Vegetation/Island/ATTRIBUTION.txt` 和 `../Shared/Vegetation/Meadow`。
