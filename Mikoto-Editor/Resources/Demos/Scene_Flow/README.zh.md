# 场景流程

在 Mikoto 上实现的 Unreal 式玩法框架：贯穿所有关卡的 Game Instance，每个关卡各自的 GameMode 和 GameState，可流式载入和卸载的子场景，场景间的淡入淡出，以及加载场景。

首先打开标题场景。按 Enter：画面淡入加载场景，同时在后台读取第 1 关，然后进入第 1 关。收集金币，走上绿色出口即可到达第 2 关；它的出口返回标题，标题会显示本次游玩的总计。

在第 1 关，橙色踏板会把奖励房间（ `Scene/Bonus_Room.mktscn` ）载入到关卡旁边，再次踩下则卸载。

## 站点

### 第 1 关

五枚金币和一个绿色出口。顶部的总数来自 GameInstanceSubsystem，所以到下一关仍继续累计，而本关的 GameMode 和 GameState 随关卡结束。橙色踏板会带来奖励房间。

### 第 2 关

同样的规则，重新创建。它的出口返回标题。

## 什么在哪里运行

- `FlowGame` 是 Game Instance（ 项目设置 > Game classes ）。它随 Play 开始，也随 Play 结束。
- `ScoreSubsystem` 是一个 GameInstanceSubsystem：自动创建，在每次 `SceneManager.LoadScene` 之间保留金币和关卡数。
- `LevelMode`（ 默认 GameMode ）和 `LevelState`（ 默认 GameState ）随每一关重建。`Goal` 请求 GameMode 结束关卡；`Coin` 在 GameState 中计数。
- `StreamSwitch` 调用 `SceneManager.LoadSceneAdditive` 和 `UnloadScene`；`TitleMenu` 调用 `SceneManager.LoadSceneWithLoadingScreen`；`LoadingScreen` 显示 `SceneManager.LoadingProgress`。
- 在 Play 期间，层级面板的 `Game` 下显示游戏层：`Game Instance`、`Level rules` 和 `Screen fade`。

WASD 行走，Shift 奔跑，空格跳跃；按住鼠标右键环视。
