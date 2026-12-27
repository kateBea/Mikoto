# 脚本进阶

脚本之间的协作：七个站点，包括互相使用的行为、物理、协程、新建 Actor、引擎组件、输入动作和可编写脚本的资源，每个都以 C#、Lua 和 C++ 并排呈现。从世界选择器打开，按下 Play，然后点击游戏视图。

用 WASD 行走（ Shift 奔跑，空格跳跃 ）；按住鼠标右键环视，用滚轮缩放。R 让玩家回到起点。

## 站点

### 多个行为，一个 Actor

一个 Actor 可以有许多行为，语言不限。它们像查找组件一样找到彼此：C# 用 GetComponent<Spinner>()，Lua 用 actor:GetBehaviour( "Spinner" )，C++ 用 GetBehaviour<Spinner>( actor )。RequireComponent 会随行为一起加上所需的那个。

每个立方体都有一个 Spinner 和一个 SpinBooster。按住 B：SpinBooster 会让 Spinner 加速，并点亮立方体。

### 脚本中的物理

Physics.Raycast 找出光线击中的东西：每台扫描仪来回扫动，光束停在柱子上（ 或你身上 ）。按 V：箱子用 Rigidbody.AddForce 跳起，每次落地由 OnCollisionEnter 报告。走上踏板：触发 OnTriggerEnter 和 OnTriggerExit，因为触发器碰撞体报告的是重叠，而不是碰撞。

### 协程

协程是可以等待的函数：C# 用 IEnumerator 和 yield，Lua 用 coroutine.yield，C++ 用 co_await。StartCoroutine 启动它；WaitForSeconds、WaitUntil 和 WaitWhile 让它跨帧暂停。

每盏灯用一个循环切换颜色，Update 中没有计时器。按住 P 让灯保持红色（ WaitWhile ）。

### 创建和移除 Actor

Actor.Instantiate 复制一个 Actor（ 连同子级、组件和行为 ）；Actor.Destroy 移除一个。每座喷泉复制它隐藏的小球，直到对象池装满，之后用 SetActive 重复使用最旧的球：池满之后不再新建 Actor。

按 X：对象池被销毁并重新填充。

### 引擎组件

脚本驱动引擎的组件：每盏灯都在闪烁（ Light ），按 J、K 或 L 会让对应的舞者换舞（ Animator.CrossFade ）、喷出粒子（ ParticleSystem.Restart ）、响起铃声（ AudioSource.PlayClip ），并在屏幕上统计按键次数（ Canvas.SetText，右上角 ）。

### 输入动作

输入动作命名的是玩家做什么，而不是按哪个键：项目设置 > Input actions 把 Horizontal、Vertical 和 Jump 绑定到 WASD、方向键以及手柄的左摇杆和下方按钮。Input.GetAxis 和 GetActionDown 按名称读取它们。

行走，使用方向键或手柄：圆盘会跟随这些动作。

### 可编写脚本的资源

可编写脚本的资源是存放在单独文件里的数据（ 即 Unity 的 ScriptableObject ）：一个 ColorScheme 类，以及由它生成的 Warm 和 Cool 文件（ Assets/Data ）。每盏灯的 SchemeLamp 指定一个文件；指定同一文件的灯共用它。

在 Play 中打开一个文件（ 在内容浏览器中双击 ）并更改颜色：所有使用它的灯都会跟着变。

## 脚本在哪里

- C#：`Assets/Scripts/CSharp`；Lua：`Assets/Scripts/Lua`；C++：`Assets/Scripts/Cpp`。
- `Assets/Audio/Chime.wav` 是为这个演示合成的铃声。

玩家使用共用的 C# 行为 `ThirdPersonPlayer`。
