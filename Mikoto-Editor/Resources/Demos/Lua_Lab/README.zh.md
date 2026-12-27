# Lua 实验室

Mikoto 的 Lua 是 Luau：可以添加类型，循环不会卡死游戏，需要的脚本还能编译成原生代码。

打开 `Scene/Lua_Lab.mktscn` 并按下 Play。用 WASD 行走（ Shift 奔跑，空格跳跃 ），按住鼠标右键环视，用左键点击控制台。

## 站点

### 类型

`Turret.lua` 以 `--!strict` 开头，并写明各字段的类型。把其中的 `Magnitude` 改成 `Magnitud` 并保存：编译器状态会指出文件和行号。没有类型的脚本照旧运行。

### 无限循环

点击控制台：脚本永远不会离开循环，游戏等待两秒，然后循环以一条指明行号的错误结束。

### 解释器与原生代码

两群鸟运行同一个脚本。右边的以 `--!native` 开头，所以被编译成机器码。牌子显示两者各自 200 只鸟走一步的耗时。

### 基准测试

点击控制台，查看三个循环的耗时：数值运算、调用引擎，以及 `Vector3`。

## 说明

- `Vector3` 是语言自带的值类型：不产生垃圾，也不能就地修改。请写成 `v = Vector3( v.X, 2, v.Z )`。
- 数值属性默认是 Float。整数要这样写明：`Count = { Type = "Int", Default = 200 }`。
- 原生代码对在循环中做大量数学运算的脚本有帮助，对调用引擎没有作用。
- 每个脚本都有自己的全局变量。脚本之间共享的内容放在 `Shared` 表里。
- 其余内容以及如何设置 VS Code，见引擎源码中的 `Scripting.md`。

## 脚本

`Assets/Scripts/Lua`：`Turret`、`Circler`、`EndlessLoop`、`FlockInterpreted`、`FlockNative`（ 代码相同 ）和 `Benchmark`。`Assets/Scripts/CSharp` 里是共用的玩家脚本。
