# ClarityMeter (VST3)

专为 FL Studio Master 轨设计的清爽极简风 **实时频谱与响度监测 VST3 插件**（基于 C++17 + JUCE 8 + CMake）。

## 核心功能

- **实时 FFT 频谱分析（4096 点）**：20 Hz–20 kHz 对数频率轴、Hann 窗平滑、支持 **Flat / +3 dB/oct / +4.5 dB/oct** 斜率切换、**Peak Hold** 峰值保持与 **Freeze** 冻结画面。
- **鼠标悬停精准读数**：在频谱区移动鼠标，实时显示当前频率、对应音高（如 `440 Hz (A4)`）及 dB 值。
- **ITU-R BS.1770-4 K-加权响度表**：同时显示 **Integrated（积分）**、**Short-Term（3 秒短期）**、**Momentary（400 ms 瞬时）** LUFS，带标准绝对/相对门限与一键 Reset。
- **立体声电平与相位相关性表**：L/R 实时电平条 + 峰值保持 + Max Peak 削波红警（≥ -0.3 dBFS），底部附带 `-1` 至 `+1` 相位相关性条。
- **零染色直通**：纯监测插件，不改动音频信号，无额外延迟。

---

## 方式 A：不想装本地编译器？用 GitHub Actions 云端编译（最省事）

1. 在 GitHub 新建一个仓库（公开或私有均可），把本文件夹里的所有文件（含 `.github/workflows/build-vst3.yml`）上传进去。
2. 打开仓库顶部的 **Actions** 页面，等待 `Build ClarityMeter VST3 (Windows)` 自动跑完（约 2–4 分钟）。
3. 点击该次运行记录，在页面底部的 **Artifacts** 下载 `ClarityMeter-Windows-VST3.zip`。
4. 解压得到 `ClarityMeter.vst3` 文件夹。

## 方式 B：Windows 本机编译

1. 安装 [Visual Studio 2022 Community](https://visualstudio.microsoft.com/)（勾选 **使用 C++ 的桌面开发**）和 [CMake](https://cmake.org/download/)。
2. 双击运行根目录下的 `build_windows.bat`（首次运行会自动拉取 JUCE 8.0.4）。
3. 编译完成后，插件位于：
   `build\ClarityMeter_artefacts\Release\VST3\ClarityMeter.vst3`

---

## 安装到 FL Studio

1. 把编译得到的 **`ClarityMeter.vst3`** 整个文件夹复制到：
   `C:\Program Files\Common Files\VST3\`
2. 打开 FL Studio → 顶部菜单 **Options → Manage plugins**。
3. 点击左上角 **Find installed plugins** 扫描完成后，在列表里勾选 `ClarityMeter`。
4. 在混音台 **Master** 轨插槽加载即可使用。
