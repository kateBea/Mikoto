# Building Mikoto Engine

Mikoto uses C++26 and CMake. The instructions below cover Windows x64 with MSVC
and Ubuntu 26.04 x64 with GCC 15.

## Prerequisites

### Windows

Install:

- [Visual Studio 2026](https://visualstudio.microsoft.com/) with **Desktop development with C++** and the Windows SDK.
- **CMake 3.30 or newer**, **Ninja**, **Git**, and **Python 3**.
- [Vulkan SDK](https://vulkan.lunarg.com/) and a current GPU driver.
- [.NET 10 SDK](https://dotnet.microsoft.com/en-us/download/dotnet/10.0) for C# scripting. The runtime alone is not enough.

Run the build commands from an **x64 Native Tools Command Prompt** or an
x64 Developer PowerShell so that MSVC and the Windows SDK are available.
Windows builds require an MSVC-compatible toolchain; MinGW is not supported.

### Linux

Install the development packages before configuring CMake:

```bash
sudo apt update
sudo apt install -y \
  build-essential gcc-15 g++-15 cmake git ninja-build python3 python3-venv pkg-config \
  curl wget ca-certificates zip unzip tar xz-utils autoconf autoconf-archive automake libtool libltdl-dev \
  bison flex gperf patch \
  xorg-dev libwayland-dev wayland-protocols libxkbcommon-dev \
  libxkbcommon-x11-dev libgtk-3-dev libdbus-1-dev \
  libasound2-dev libpulse-dev libudev-dev libdrm-dev libgbm-dev \
  libgl1-mesa-dev libegl1-mesa-dev \
  libvulkan-dev vulkan-tools vulkan-validationlayers \
  libssl-dev libpng-dev libprotobuf-dev protobuf-compiler
```

Install the **.NET 10 SDK** using the
[Ubuntu installation instructions](https://learn.microsoft.com/en-us/dotnet/core/install/linux-ubuntu-install).
Check that `dotnet --list-sdks` lists a 10.x SDK.

Luau 0.751 ( the Lua the scripts run in ) is downloaded and built with the engine
in both dependency modes. A separate Lua installation is not required.

## Dependencies

CMake downloads and configures dependencies automatically. The first configuration
can take a while.

By default, Mikoto uses **vcpkg** when it is available, otherwise **FetchContent**.
Set `VCPKG_ROOT` to an existing vcpkg installation to use it. You do not need to
run `vcpkg install` separately.

To install vcpkg on Windows:

```powershell
git clone https://github.com/microsoft/vcpkg.git C:\dev\vcpkg
& C:\dev\vcpkg\bootstrap-vcpkg.bat -disableMetrics
$env:VCPKG_ROOT = 'C:\dev\vcpkg'
```

On Linux:

```bash
git clone https://github.com/microsoft/vcpkg.git "$HOME/vcpkg"
"$HOME/vcpkg/bootstrap-vcpkg.sh" -disableMetrics
export VCPKG_ROOT="$HOME/vcpkg"
```

These variables apply to the current shell. Set `VCPKG_ROOT` in your environment
permanently if you want your IDE and future shells to use it.

Keep the repository's custom triplets: `x64-windows-mikoto` and
`x64-linux-mikoto`.

Library versions are pinned to stable releases. Updating these pins can rebuild
affected packages; subsequent builds reuse vcpkg's binary cache.

### Slang

Mikoto uses Slang **2026.24.2**. By default it takes the official binaries that come
with the repository, for Windows and Linux on x64:

- Windows: `Mikoto/Vendor/Slang/slang-2026.24.2-windows-x86_64`
- Linux: `Mikoto/Vendor/Slang/slang-2026.24.2-linux-x86_64-glibc-2.28`

`-DMKT_BUILD_SLANG=ON` builds the same version with the engine instead, with
link-time optimization. That takes longer, isn't faster at compiling shaders, and is
only for changes to Slang itself; on platforms without binaries it happens by itself.
The application chooses: the editor's value is in
`Mikoto-Editor/EngineOptions.cmake`, together with what else it wants of the engine.
A change in that file counts in an existing build folder too.

To use the same release from another folder, set
`-DMIKOTO_SLANG_ROOT="C:/path/to/slang"`. Either way, the compiler and the optimizer
that it loads are copied beside the editor and the standalone player.

## Building the Project

Clone the repository:

```bash
git clone https://github.com/kateBea/Mikoto.git
cd Mikoto
```

### Windows

```powershell
cmake --preset windows-release
cmake --build --preset windows-release --parallel 4
cd build/windows-release/Mikoto-Editor
.\MikotoEditor.exe
```

### API reference

The C++ reference is made from the comments in the headers. It needs
[Doxygen](https://www.doxygen.nl/download.html) 1.11 or later on the path:

```powershell
cmake -S Docs -B build/docs
cmake --build build/docs --target MikotoDocs        # build/docs/html/index.html
cmake --build build/docs --target MikotoDocsCheck   # lists types without a description
```

`Docs` is a project of its own, so it needs no compiler. `-DMIKOTO_BUILD_DOCS=ON` adds the same two
targets to the engine's project.

### Linux

```bash
CC=gcc-15 CXX=g++-15 cmake --preset linux-release
cmake --build --preset linux-release --parallel 4
cd build/linux-release/Mikoto-Editor
./MikotoEditor
```

Run from the executable's directory so the editor can find its resources.

### Presets

Every preset exists for configuring and for building under the same name, and has a folder of
its own, `build/<preset>`. All of them use Ninja.

| Preset | What it is for | Libraries from | Builds |
| --- | --- | --- | --- |
| `windows-debug`, `linux-debug` | Finding mistakes: with checks and debug symbols, and without optimization, so it runs slowly. | vcpkg, or else FetchContent | the editor |
| `windows-release`, `linux-release` | Everyday use: fully optimized. **Start here.** | vcpkg, or else FetchContent | the editor |
| `windows-relwithdebinfo` | Profiling, and debugging at nearly full speed: optimized, with debug symbols. | vcpkg, or else FetchContent | the editor |
| `windows-source-release`, `linux-source-release` | The same as `-release`, but never with vcpkg, even if it is installed. | FetchContent | the editor |
| `windows-distribution`, `linux-distribution` | The editor for others: see [Giving the editor to others](#giving-the-editor-to-others). | vcpkg, or else FetchContent | the editor and the player, in `Distribution/Mikoto` |
| `android-release` | The player for phones: see [Games for Android](#games-for-android). | vcpkg only | the player |

**vcpkg, or else FetchContent** means that CMake looks for vcpkg: in `VCPKG_ROOT`, then on the path. Without it,
CMake downloads the sources of the libraries and builds them together with the engine. What it chose is in the
output of the configure step, in the line that starts with `Mikoto dependencies:`. The two differ in this:

| | vcpkg | FetchContent |
| --- | --- | --- |
| **You install** | vcpkg | nothing else; on Linux the system's PNG, OpenSSL and Protobuf packages from above are used |
| **Libraries are built** | once, when CMake configures, and kept for every build folder; a few, such as Luau, are built with the engine | with the engine, again in every build folder |
| **A new build folder** | is ready quickly, because the libraries come from vcpkg's cache | takes as long as the first one |
| **To insist on it** | `-DMIKOTO_DEPENDENCY_PROVIDER=VCPKG` | a `-source-release` preset, or `-DMIKOTO_DEPENDENCY_PROVIDER=FETCHCONTENT` |

A build folder stays with what it was made with. Use a new one after installing vcpkg, or when you change the
compiler or the triplet.

The build presets of the editor leave out the player. To build it as well:

```powershell
cmake --build --preset windows-release --target MikotoEditor MikotoRuntime --parallel 4
```

## Build Options

Windowing and input use SDL3 for both the editor and standalone runtime.

Pass options when configuring, for example:

```bash
cmake --preset windows-release -DMIKOTO_ENABLE_DOTNET_SCRIPTING=OFF
```

| Option | Purpose |
| --- | --- |
| `MIKOTO_BUILD_EDITOR=OFF` | Skip the editor. |
| `MIKOTO_BUILD_RUNTIME=OFF` | Skip the standalone player. |
| `MIKOTO_ENABLE_DOTNET_SCRIPTING=OFF` | Build without C# hosting or the .NET SDK requirement. |
| `MIKOTO_ENABLE_TRACY_PROFILING=ON` | Enable Tracy profiling. |
| `MIKOTO_EDITOR_TRACY_VIEWER=ON` | Add the Instrumentation panel for saved `.tracy` captures. |
| `MIKOTO_DEPENDENCY_PROVIDER=VCPKG` | Require vcpkg instead of automatic detection. |
| `MKT_BUILD_SLANG=ON` | Build Slang with the engine instead of using the shipped binaries. |
| `MIKOTO_SLANG_ROOT=/path/to/slang-sdk` | Take the shipped Slang binaries from another folder. |
| `MIKOTO_EDITOR_USE_WINMAIN=ON` | Start the Windows editor without a console. |
| `MIKOTO_DISTRIBUTION=ON` | Build the editor for others to use: no build type in its title bar. |
| `MIKOTO_DISTRIBUTION_DEMOS=OFF` | Leave the demos out of `MikotoDistribution`. |
| `MIKOTO_MODULES=Networking` | Request additional engine modules, including for application-free builds. |

The `Engine` foundation module owns application/layer lifecycle, engine service
scheduling and the runtime console.
Use `<Engine/Engine.hh>` and `mikoto::engine::Engine` to bootstrap an application.
Core owns TimeService, SystemStats and LocalizationService, alongside the generic
service contracts/dependency traits and utility types;
`<Core/Time.hh>` provides time values without starting engine services.
Each concrete service declares its dependencies beside its class. Initialization
dependencies also order shutdown; update dependencies only order subsystem ticks.

Each engine module keeps its dependency lookup, source download, and linkage in
`Mikoto/<module>/Dependencies.cmake`. The module's `CMakeLists.txt` lists its own
sources. Shared application resource and runtime copying lives in
`CMake/Deployment.cmake`.

### GPU crash dumps

The editor writes a report when the GPU crashes ( see [Where files are saved](#where-files-are-saved) ).
With NVIDIA's Nsight Aftermath SDK it also writes a dump that names the
shader and its line. The SDK needs an NVIDIA account to download, so CMake does not
fetch it: unpack it and configure with `-DMIKOTO_AFTERMATH_SDK_ROOT=<folder>`.
`renderer.crash_diagnostics` in `app-config.toml` picks `off`, `basic` or `full`.

## Development Environments

### Visual Studio

Open the repository folder and select a Windows CMake preset. Build
`MikotoEditor` and use its output directory as the debugging working directory.

### CLion

Open the repository and select an x64 Visual Studio toolchain on Windows, or GCC
on Linux. Use the matching CMake preset and set the run working directory to the
editor's output directory.

## Standalone Player

The `MikotoRuntime` executable is built in the corresponding `Mikoto-Runtime`
output directory. Run it from there:

```powershell
.\MikotoRuntime.exe --project C:\path\to\Game.mktprj --api vulkan
```

`--api` also takes `d3d12`, `d3d11`, `opengl` and `opengles`; without it, the project's own graphics API counts.
DirectX 11 and OpenGL draw a simpler picture. `opengles` is OpenGL ES 3.2, which phones have: it shows on a computer
what a game looks like there, if the driver offers it. On Linux, use `./MikotoRuntime`. The startup scene must have an
active Main Camera.

Games that are played together can host, join or serve from the command line. `--server` needs no
window, no graphics card and no sound card:

```powershell
.\MikotoRuntime.exe --project C:\path\to\Game.mktprj --server --port 7777 --scene Scene/Arena.mktscn
.\MikotoRuntime.exe --project C:\path\to\Game.mktprj --connect 192.168.0.7
```

Two options look into a game, a packaged one as well. `--perf` shows over the picture what a frame costs the
graphics card. `--debug-view` shows what the renderer sees: `wireframe`, `overdraw`, `normals`, `color`, `depth`,
`motion`, `lods` or `lights`. It needs Vulkan or DirectX 12, and it is refused together with `--server`, `--host` and
`--connect`, because some views show what is behind walls:

```powershell
.\MikotoRuntime.exe --project C:\path\to\Game.mktprj --perf --debug-view wireframe
```

To package a game into a new directory:

```powershell
.\MikotoRuntime.exe --project C:\path\to\Game.mktprj --package C:\path\to\ShipGame
.\MikotoRuntime.exe --project C:\path\to\Game.mktprj --package C:\path\to\ShipServer --server --port 7777
```

The package contains a `game.yaml` manifest. Launch the player beside that
manifest to load the game. Keep game assets inside the project before packaging, and build its C# and
C++ scripts first: the editor does when it opens the project. With `--server`, `--host` or `--connect` the packaged
game does the same when it is opened, and the manifest's `Network` entry says so. A packaged server has
a console, every other game only its window. What the engine and the scripts log is in the game's `Logs` folder.
The engine's resources go along ( about 30 MB ), the editor's never do.

`--package` makes a plain folder for the system it runs on. To make a game for others, use *File > Export* in the
editor, or the same from the command line:

```powershell
.\MikotoRuntime.exe --project C:\path\to\Game.mktproj --export
.\MikotoRuntime.exe --project C:\path\to\Game.mktproj --export --system windows --system linux --player linux=C:\Mikoto-linux --to C:\Builds
```

Both use what the *Export* window says: name, version, icon, first scene, kind, texture quality, systems and
folder. It is saved in the project. For each system there is a folder such as `Onikiri-0.1.0-windows`, and a `.zip`
or `.tar.gz` of it. The program is called like the game. On Windows it has its icon, name and version; on Linux,
`add-to-menu.sh` puts it into the menu of the desktop.

Nothing is compiled for another system. Its game is made with the finished player from Mikoto's
[release](https://github.com/kateBea/Mikoto/releases) for that system, of the same version: unpack it and
say where it is, in the window or with `--player`. C++ scripts run only on the system that they were compiled on.
Shaders that the editor has compiled go along, so that the game starts faster the first time.

### Games for Android

A game for phones and tablets is one file, such as `Onikiri-0.1.0-android.apk`. The editor makes and signs it by
itself, but it needs Mikoto's player for Android, which is built once. That takes the NDK, a platform and the build
tools of Android. Android Studio installs them: on its first page, *More Actions > SDK Manager*, a platform, and in
*SDK Tools* the *NDK (Side by side)*, release 29 or newer, *Android SDK Build-Tools* and *Android SDK Platform-Tools*.
Mikoto for the computer has to be built first, because the build uses one of its tools. Then:

```powershell
cmake --preset android-release
cmake --build --preset android-release --parallel 4
```

It needs [vcpkg](#dependencies), which compiles the libraries for phones with the same NDK. If Android Studio put
its files somewhere else, `MIKOTO_ANDROID_SDK` and `MIKOTO_ANDROID_NDK` say where, and `MIKOTO_HOST_BUILD` names the
build folder for the computer if it isn't in `build`. The player is in `build/android-release/Mikoto-Runtime`, and the
editor and `--export --system android` find it there. `Symbols` beside it has the library with its debug information.

The game runs on Android 9 and newer with a 64-bit ARM processor and OpenGL ES 3.2. It always draws with OpenGL ES,
whatever the project says, and brings every shader along, because nothing can be compiled there. To see on the computer
what it looks like, start the project with `--api opengles`. Textures are compressed into ASTC, which phones read, so
exporting for Android and for a computer at once prepares them twice. Luau scripts run as everywhere; C# and C++ scripts don't.

The *Export* window asks for the ID that phones know the game by, how it is held, and the key that it is signed with.
Without a key, Mikoto makes one that is good for trying the game out ( `android-test-key.p12` beside the preferences ).
Shops want one of your own, as a keystore that Android Studio or `keytool` makes. From the command line its password is
in the variable `MIKOTO_ANDROID_KEY_PASSWORD`. Keep the keystore safe: phones take an update only from the same key.

*Run on phone* installs the finished game on every connected phone and starts it. For that, turn on *USB debugging* in
the developer options of the phone and connect it with a cable. Without a cable, copy the file to the phone and open it.
What the engine and the scripts log is in the phone's own log:

```powershell
adb logcat -s Mikoto SDL AndroidRuntime
```

Google Play takes app bundles ( `.aab` ), which Mikoto doesn't make yet.

## Giving the editor to others

A build folder holds much that only the build needs. The target `MikotoDistribution` puts what the editor
needs to run into a folder of its own, ready to be zipped. Nothing else builds it:

```powershell
cmake --preset windows-distribution
cmake --build --preset windows-distribution --parallel 4
```

On Linux the presets are called `linux-distribution`. The result is in `build/<preset>/Distribution/Mikoto`:
the editor with its libraries, resources and licenses, and in `Player` the standalone player, which packages
games. The folder is made anew every time, so don't keep anything in it.

These presets build the editor without its console, without profiling and without the build type in its title
bar. On Windows the `.pdb` files stay in the build folder: keep them to read crash reports from others. The
target works with every other preset too, for a quick look at what would be shipped:

```powershell
cmake --build build/windows-relwithdebinfo --target MikotoDistribution
```

The demos are about 2 GB of it. `-DMIKOTO_DISTRIBUTION_DEMOS=OFF` leaves them out. The editor needs nothing
installed on Windows but a graphics driver; C# scripts need the .NET 10 SDK and C++ scripts a compiler, as here.

### Making a release

GitHub builds it. Push the commit to `develop`, wait until *Windows* and *Linux* are green, then tag it:

```powershell
git tag v0.1.0-alpha
git push origin v0.1.0-alpha
```

*Release* on the Actions page builds `windows-distribution` and `linux-distribution`, and makes a draft release
with the editor and player for each system, the demos, and the `.pdb` files. The tag is the version in the files'
names; one with a `-` in it becomes a pre-release. Only people who can write to the repository see the draft.
Try it, then press **Publish**.

*Run workflow* on the same page builds the files without a release. They are kept for 7 days.

## Resources

| Folder | What it holds | Copied to |
|---|---|---|
| `Mikoto/Resources` | the engine's: shaders, fonts, basic shapes, texts | `Resources` beside the editor and the runtime |
| `Mikoto-Editor/Resources` | the editor's: demos, prefabs, templates, themes, icons | `Resources/Editor` beside the editor |

Building an application copies only the files that changed, and removes the copies of files that
are gone ( `CMake/DeployResources.cmake` ).

A saved file names the engine's resources with `engine:/`, such as `engine:/Shapes/cube/scene.gltf`,
and every other file relative to itself.

## Where files are saved

The editor and the player keep their files in the user's folders, and what belongs to a project in
the project. Close the program before deleting any of them. Caches and temporary files are made
again; settings start from their defaults.

### Settings and caches

| What | Windows | Linux |
|---|---|---|
| Window layout ( `imgui.ini` ), workspaces ( `Layouts/` ), recent projects ( `Recent projects.yaml` ), the scene viewer's settings ( `Scene viewer.yaml` ) | `%APPDATA%\Mikoto\Editor` | `~/.local/share/Mikoto/Editor` |
| Preferences ( `preferences.toml` ), the key for trying out games on phones ( `android-test-key.p12` ) and your own themes ( `Editor/Themes/` ) | `%APPDATA%\Mikoto` | `~/.config/Mikoto` |
| A game's settings, one folder per project: `Settings.yaml`, or `Settings ( Editor Play ).yaml` in the editor's Play mode | `%APPDATA%\Mikoto\<project folder>` | `~/.local/share/Mikoto/<project folder>` |
| Caches: compiled shaders ( `Shaders/` ), pipelines ( `Pipelines/` ), files shared by projects ( `Shared/` ), the demos' caches ( `Projects/` ) | `%LOCALAPPDATA%\Mikoto\Cache` | `~/.cache/Mikoto` |
| GPU crash reports | `%LOCALAPPDATA%\Mikoto\CrashReports` | `~/.local/state/Mikoto/CrashReports` |
| Logs ( `mikoto-<date>-<number>.log` ) | `Logs` in the working directory | the same |
| Temporary files: builds of C++ scripts ( `MikotoNativeScripts` ) and the copies that run ( `MikotoNativeModules` ), files opened in the scene viewer ( `MikotoViewer` ), an assistant's screenshots ( `MikotoMcp` ) | `%TEMP%` | `$TMPDIR`, or `/tmp` |

On Linux these follow the
[XDG folders](https://specifications.freedesktop.org/basedir-spec/latest/): when set, `XDG_DATA_HOME`
replaces `~/.local/share`, `XDG_CONFIG_HOME` `~/.config`, `XDG_CACHE_HOME` `~/.cache` and
`XDG_STATE_HOME` `~/.local/state`.

A new installation takes its window layout from
`Mikoto-Editor/Resources/Templates/Layouts/Default.ini`. Delete `imgui.ini` to go back to it.

### In a project's folder

The same on every system:

| Folder | What it holds | Version control |
|---|---|---|
| `.cache` | imported textures, models, thumbnails and script builds; made again when missing | exclude |
| `.mikoto` | what undo can bring back ( `Trash/` ), Play mode's files ( `Play/` ), the assistant's access ( `Mcp.toml`, with its token ) and your instructions for it ( `AgentInstructions.md` ) | exclude, except `AgentInstructions.md` |
| `Recordings` | videos recorded from the Game view | your choice |
| `Renders` | sequence renders | your choice |

Demos ship with the editor, so their caches go to `Projects/` in the user's cache instead.

## C# Scripts

The native build produces `Mikoto.ScriptCore.dll` and stages it under
`Resources/Scripting`. Game scripts are built separately by the editor.

Opening a game project creates `Mikoto.Scripts.slnx` beside the project and
`Assets/Mikoto.Scripts.csproj` if they do not exist. Scripts under `Assets`
compile together through `dotnet build` (MSBuild). Loose scripts must belong to a
`.csproj`; there is no separate in-process compiler. Choose Visual Studio or VS
Code in **Preferences > External tools**, then select **Open script project**.

Keep the solution, project, and script files in version control. Exclude
`Mikoto.ScriptCore.generated.props`, `bin/`, and `obj/`: the generated properties
contain the local engine API path. Compilation errors appear in Compiler Status;
restart Play to use rebuilt scripts.
