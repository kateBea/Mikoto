# 物理回调

物体接触时脚本会收到什么：进入、停留和离开，实体和触发器都有。

按下 Play，走过去碰各种东西。*Try it* 显示最近一次事件；控制台保留所有事件。

## 站点

### 实体碰撞

与方块、台阶和箱子之间的 `OnCollisionEnter`、`OnCollisionStay` 和 `OnCollisionExit`。箱子是可移动的刚体，所以你能推动它。

### 绿色触发器

一个不挡路的盒子。踏入时是 `OnTriggerEnter`，在里面的每个物理步是 `OnTriggerStay`，离开时是 `OnTriggerExit`。

### 琥珀色触发器

同样的东西，方便同时用两个：把箱子推进一个，自己站在另一个里。

## 脚本

`CallbackLogger.cs` 挂在每个刚体上，记下它收到的内容。它的*标签*说明是谁在说话。
