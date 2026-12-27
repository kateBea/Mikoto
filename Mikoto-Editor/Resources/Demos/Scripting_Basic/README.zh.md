# 脚本入门

初识 Mikoto 的脚本：五个站点，每个都把同一个小类用 C#、Lua 和 C++ 并排运行。从世界选择器打开，按下 Play，然后点击游戏视图。

用 WASD 行走（ Shift 奔跑，空格跳跃 ）；按住鼠标右键环视，用滚轮缩放。R 让玩家回到起点。

## 站点

### 生命周期

行为是挂在 Actor 上的类。引擎按 Unity 的顺序以名称调用它的消息：创建时调用 Awake 和 OnEnable，第一帧之前调用 Start，之后是 FixedUpdate（ 物理步 ），每帧调用 Update 和 LateUpdate，最后是 OnDisable 和 OnDestroy。

下面的每份日志都是同一个类的 C#、Lua 和 C++ 版本（ LifecycleLog ）。按 Z：每个都会禁用自己两秒（ OnDisable、OnEnable ）。

### 变换与时间

Transform 保存 Actor 的位置：LocalPosition、LocalEulerAngles、LocalScale 及其世界空间版本，还有 Rotate、Translate 和 LookAt。

Update 每帧运行一次，而帧的长短不一：把速度乘以 Time.DeltaTime（ 距上一帧的秒数 ），运动就以秒计。Time.Elapsed 是 Play 开始以来的时间。

每个立方体都运行 Spinner：Rotate 加上 Time.Elapsed 的正弦。

### 输入

当游戏视图拥有焦点时，Input 读取键盘、鼠标和手柄：按住时用 GetKey，按下或松开的那一帧用 GetKeyDown 和 GetKeyUp，还有 MousePosition 和 GetMouseButton。

按住 J、K 或 L：C#、Lua 或 C++ 立方体会跳起（ KeyHopper ），上方的读数显示 Input 看到的内容。

### Debug 与控制台

Debug.Log、Debug.LogWarning 和 Debug.LogError 以各级别的颜色写入控制台；Lua 的 print 也一样。脚本产生的错误会在那里显示一次，并附上抛出错误的那一行。

按 N：每个球的 Greeter 会以所有级别写日志。打开控制台（ Window > Console ）阅读。

### 检查器中的字段

行为的字段会显示在检查器中：C# 的公有字段、Lua 的 Properties、C++ 的 MKT_PROPERTY 成员，支持 Header、Tooltip 和 Range。保存的值在 Play 中会恢复。

在 Play 中选中一个立方体，更改它的 Tint、Speed、Amplitude 或 Label：运行中的行为会立即采用新值。

## 脚本在哪里

- C#：`Assets/Scripts/CSharp`（ 一个项目 `Mikoto.Scripts.csproj`，由编辑器在后台构建 ）
- Lua：`Assets/Scripts/Lua`（ 每个文件一个类 ）
- C++：`Assets/Scripts/Cpp`（ 一个模块，由编辑器用 CMake 构建；MKT_ 宏标记检查器可见的内容 ）

玩家使用共用的 C# 行为 `ThirdPersonPlayer`。Scripting Medium 和 Scripting Advanced 会更深入。
