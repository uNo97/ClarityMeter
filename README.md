[readme.md](https://github.com/user-attachments/files/37081927/readme.md)
# ClarityMeter

专为 FL Studio 母带轨设计的实时频谱、LUFS 响度与立体声监测 VST3 插件。基于 C++17 与 JUCE 8 构建，零采样延迟直通，界面克制清爽。

- **在线官网与实时频谱演示**：[uno97.github.io/ClarityMeter](https://www.google.com/search?q=https%3A%2F%2Funo97.github.io%2FClarityMeter%2F)
- **直接下载（Windows 64-bit VST3）**：[ClarityMeter-Windows-VST3.zip](https://www.google.com/search?q=https%3A%2F%2Fgithub.com%2FuNo97%2FClarityMeter%2Freleases%2Flatest%2Fdownload%2FClarityMeter-Windows-VST3.zip)

## 核心功能

- **4096 点实时 FFT 频谱**：20 Hz – 20 kHz 对数频率轴、Hann 窗，支持 Mid / Side 双曲线叠加、Peak Hold 峰值保持、Freeze 画面冻结，以及 `Flat / +3 dB / +4.5 dB/oct` 三档斜率补偿；鼠标悬停可实时查看对应频率、音高（如 `440 Hz / A4`）与电平。
- **ITU-R BS.1770-4 响度监测**：内置双阶 K-加权滤波器，实时读出 Integrated、Short-Term (3s)、Momentary (400ms) LUFS 以及 Max Peak。
- **立体声场与相位分析**：Lissajous 矢量示波器配合 `-1` 至 `+1` 相位相关性表，快速排查相位抵消与声场宽度。
- **一键监听切换**：支持 `ST`（立体声）、`MONO`（单声道求和）与 `SIDE`（仅侧翼差值）实时试听对比。
- **零延迟直通**：不引入额外缓冲延迟，窗口支持自由缩放（默认 `920 × 560`）。

## 安装步骤（Windows）

1. 点击上方直链或前往 [Releases](https://github.com/uNo97/ClarityMeter/releases) 下载 `ClarityMeter-Windows-VST3.zip` 并解压。
2. 将解压后的 `ClarityMeter.vst3` 文件夹复制到系统 64 位 VST3 目录：
   ```text
   C:\Program Files\Common Files\VST3\
   ```
3. 在 FL Studio 中打开 **Options → Manage plugins → Find installed plugins**，扫描完成后勾选 `ClarityMeter` 即可挂载到 Master 轨。

## 从源码构建

项目使用 CMake 配置，并在构建时自动拉取 JUCE 8.0.4：

```bash
cmake -S ClarityMeter -B build -A x64
cmake --build build --config Release --target ClarityMeter_VST3
```

构建完成后，插件位于 `build/ClarityMeter_artefacts/Release/VST3/ClarityMeter.vst3`。仓库同时配置了 GitHub Actions，推送到 `main` 分支后会在 `windows-latest` 环境自动编译。

## 作者

Designed & built by **z7uQ**
