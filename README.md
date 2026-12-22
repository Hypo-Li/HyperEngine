# HyperEngine

HyperEngine 是一个基于 C++20、Vulkan / WebGPU（RHI 抽象）与 Slang 着色器的三维渲染引擎，当前处于快速迭代阶段，以 **Editor** 作为日常开发与验证主入口。

> **阅读前须知（事实边界）**
> - `Document/Architecture/` 与 `Document/Systems/` 用于记录当前设计与实现约束（阅读时仍需结合文档头部的状态标注与源码核对）；`Document/Archive/` 仅为历史草案与旧排查存档，**不代表当前代码实现**。
> - 实际参与编译的目标与模块以根目录及各级 `CMakeLists.txt` 为准（部分实验目录保留在仓库中作为源码参考，但未接入构建）。

---

## 目录与模块状态

| 层级 | 目录 | 职责说明 | 当前状态与定位 |
| :--- | :--- | :--- | :--- |
| **Runtime 基础** | `Source/Runtime/Core` | 基础类型、数学、内存、对象系统、反射、序列化、`Asset`、`SPSCQueue`；以及 `Event`、`Geospatial`、`Plugin` | 核心基础设施稳定；`Event` 尚无实际接入，`Geospatial` 归属待评估，`Plugin` 用于解耦解码等扩展组件 |
| | `Source/Runtime/Platform` | 窗口（GLFW）、输入按键、文件映射、HTTP、动态库加载 | 较冷区域，改动频率低 |
| | `Source/Runtime/RHI` | 图形硬件抽象层（CommandList、Device、Swapchain 等） | 接口已定型，仅在引入新渲染特性（如未来 RayTracing）时扩展 |
| | `Source/Runtime/Vulkan` | Vulkan 后端实现（volk + VMA） | **主力渲染后端** |
| | `Source/Runtime/WebGPU` | WebGPU 后端实现（Dawn） | **追赶/实验阶段**；新增或修改渲染 Pass 时需同步兼顾 WebGPU |
| | `Source/Runtime/RenderBase` | `RenderGraph`、资源代理（`Proxy`）、`FrameContext`、延迟任务队列、渲染前后端同步、Shader 基础设施 | **架构已定型、核心稳定**；`Profiling` 与部分 `GpuResource` 辅助类待后续整改，未来可能因多窗口/多 CommandBuffer 进行大改 |
| **Runtime 上层** | `Source/Runtime/Renderer` | 场景渲染器、渲染管线与具体 RenderPass 实现 | **活跃重构/待整理区**：单 Pass 骨架已定，但包含大量半成品特性（Lumen 已接入待优化、VirtualGeometry 接入中、Atmosphere 缺多光源适配、Globe 待深测、GSplat 未正式接入） |
| | `Source/Runtime/PassShaders` | 构建期将引擎内置 PassShader 预编译为 SPIR-V / WGSL | 由 CMake 自动生成，与 `Shader/` 目录组织均计划后续重构 |
| | `Source/Runtime/Engine` | 引擎逻辑层门面：`Scene` / `Entity` / `Component` / `Prefab`、材质、网格、物理、输入、`RenderSystem`、`ScriptSystem` | **结构较整洁**，上层应用仅应通过此层与引擎交互 |
| **脚本系统** | `Source/Runtime/DotNetRuntime` / `CSharpBinding` | 基于 .NET 的 C# 运行时与引擎绑定 | 负责 **Gameplay / 组件逻辑**，仅在 Scene Play 时执行；关注性能与结构 |
| | `Source/Runtime/PythonBinding` | 基于 pybind11 的 Python 绑定（受 `HYP_ENABLE_PYTHON_BINDINGS` 控制） | 定位为 **编辑器辅助脚本**（对标 Blender Python），非 Gameplay 运行时 |
| **Editor & 工具** | `Source/Editor/Editor` | 编辑器主程序与所有窗口（`MainEditor`、各资产编辑器、`Viewport`、`PropertyEditor`、`Visualizer`） | **当前主运行入口**；用于快速验证 Runtime，结构较乱，待 Runtime 稳定后重构 |
| | `Source/Editor/HypImGui` | ImGui 封装控件 | 保持现状即可 |
| | `Source/Editor/MeshUtility` / `TextureUtility` / `FontUtility` | 借助三方库做离线/编辑器预处理，通过 `ModuleServiceRegistry` 向引擎提供服务，避免污染运行时依赖 | 重点关注**执行效率** |
| | `Source/Editor/ShaderCompiler` / `ScriptCompiler` | 隔离编译依赖的编译器封装 | 满足编译隔离与基础编译功能即可 |
| | `Source/Editor/LanguageIntelligence` | 编辑器内 Slang（需结合引擎内置上下文做补全与报错）与 C#（仅需基础高亮）的语法支持 | 暂满足需求；C# 深度开发定位在外部 IDE |
| | `Source/Editor/AssetInterchange` / `McpServer` | 资源导入导出抽象 / 对外 MCP 服务（`McpServer` 受 `HYP_ENABLE_PYTHON_BINDINGS` 控制） | 实现先行，**均计划后续重新设计** |
| | `Source/Tool/AssetCreator` | 独立命令行资产导入与 `.asset` 构建工具 | 配合 `Script/AssetPorting/` 等离线资产管线使用 |
| **Plugins & Test** | `Source/Plugins/*` | 插件（`JpegDecoder`、`PngDecoder`、`TiffDecoder`） | 通过插件机制解耦核心依赖 |
| | `Source/Test/*` | `Earth` / `GSplat2`（新功能 PoC）、`BarrierRepro`（同步复现）、`RenderTest`（基本弃用）；未接入构建的 `RayTracing` / `VirtualGeometry`（源码参考） | **勿将 Test 或 PoC 当作引擎正式架构规范** |
| **资产与脚本** | `Shader/`、`Asset/`、`Project/`、`Resource/`、`Script/` | Slang 着色器源码、引擎内置资产、工程资产、运行时资源、离线转换脚本（含 `Script/AssetPorting/`） | — |

---

## 核心架构与关键入口

### 1. 逻辑 / 渲染双线程与帧循环

- **主循环**：`Engine`（`Source/Runtime/Engine/Engine.cpp`）驱动输入更新、`Scene::tick()`，并通过 `RenderFrontend` / `RenderBackend` 与渲染侧交互。
- **数据同步**：逻辑侧通过 `Proxy`（`Source/Runtime/RenderBase/Proxy/`）与单生产者单消费者队列（`SPSCQueue` / `RenderCommandQueue`）向渲染侧提交更新。
- **渲染调度**：渲染线程由 `FrameContext` 管理帧生命周期，经 `SceneRenderer`（`Source/Runtime/Renderer/SceneRenderer.cpp`）向 `RenderGraph`（`Source/Runtime/RenderBase/RenderGraph/`）注册 Pass 与瞬态资源，完成编译、屏障推导与执行。
- 开启 `HYP_SINGLE_THREADED_RENDERING` 时可退化为单线程执行，便于调试同步问题。

### 2. Shader 双轨制

- **PassShader（引擎内置 Pass）**：位于 `Shader/`，在 CMake 构建期由 `PassShaders` 预编译为 SPIR-V 与 WGSL，避免运行时编译开销并提前暴露语法错误。
- **MaterialShader（用户材质）**：在编辑期由 `ShaderCompiler` 编译；规划未来通过 Cook 打包进资产以移除运行时编译器依赖（当前尚未实现 Cook）。

### 3. 常用入口索引

- **Editor 启动入口**：`Source/Editor/Editor/Main.cpp`、`Source/Editor/Editor/Editor.cpp`
- **Engine 逻辑门面**：`Source/Runtime/Engine/Engine.h`、`Source/Runtime/Engine/Framework/Scene.h`、`Source/Runtime/Engine/Rendering/RenderSystem.h`
- **配置读写**：`Source/Runtime/Engine/Config.h`
- **RHI 抽象**：`Source/Runtime/RHI/CommandList.h`
- **RenderBase 核心**：`Source/Runtime/RenderBase/RenderGraph/RenderGraph.h`、`Source/Runtime/RenderBase/FrameContext.h`、`Source/Runtime/RenderBase/RenderFrontend.h`
- **Renderer 管线入口**：`Source/Runtime/Renderer/SceneRenderer.h`、`Source/Runtime/Renderer/RenderPipeline.h`
- **命令行资产工具**：`Source/Tool/AssetCreator/Main.cpp`

---

## 构建与运行约定

### 环境要求

- **操作系统与工具链**：Windows + MSVC / Visual Studio（Linux 仅早期做过理论兼容测试，根目录 `.sh` 脚本已过时不可用）
- **CMake**：≥ 4.2.3，C++20
- **外部依赖与环境变量**：
  - `VCPKG_ROOT`：`CMakePresets.json` 的 `vcpkg` 预设直接引用 `$env{VCPKG_ROOT}/scripts/buildsystems/vcpkg.cmake`
  - **Vulkan SDK**（如 `VULKAN_SDK`）：`Source/Runtime/Vulkan/CMakeLists.txt` 通过 `find_package(Vulkan REQUIRED)` 查找
  - **.NET SDK**：本机已安装 .NET（当前开发环境使用 .NET 10），供 `DotNetRuntime`（`nethost`）与 `ScriptBuildService` 加载及构建 C# 脚本

### 配置与构建

```powershell
# 使用 vcpkg 预设配置（输出目录为 Build/）
cmake --preset vcpkg

# 构建 Editor（或所需目标）
cmake --build Build --target Editor --config Debug
```

### 常用 CMake 开关

| 选项 | 默认值 | 说明 |
| :--- | :--- | :--- |
| `HYP_RHI_COMMAND_RECORDING_IMMEDIATE` | `ON` | RHI `CommandList` 使用立即录制模式（便于调试；关闭则先录制 opcode 再在提交时重放） |
| `HYP_ENABLE_PYTHON_BINDINGS` | `OFF` | 开启后会通过 vcpkg 拉取编译 `python3`，并启用 `PythonBinding`、`McpServer` 与 `Test` |
| `HYP_SINGLE_THREADED_RENDERING` | `OFF` | 关闭独立渲染线程，改为单线程渲染 |

### 运行约定

- **日常运行目标**：直接运行 `Build/` 下对应配置目录中的 `Editor.exe`（`Debug` 或 `Release`）。
- **无需仓库根目录作为工作目录**：`CMake/GenerateDevConfig.cmake` 会在构建后自动向可执行文件同级目录写入/合并 `config.json`，用于定位源码树中的 `Asset/`、`Project/Asset/`、`Resource/` 和 `Shader/`；若缺少 `config.json`，引擎会回退到可执行文件同级相对路径。
