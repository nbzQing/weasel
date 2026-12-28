# 构建 0.18.0.9

以官方小狼毫 0.18.0（4a21139）为基础。使用 Windows x64、Visual Studio 2022 的 C++ 和 ATL 组件、Windows SDK 10.0.22621、Boost 1.84、PowerShell 7、7-Zip、NSIS 3 和 xmake。请在干净的工作目录运行，设置 BOOST_ROOT 指向已构建 x86 与 x64 的 Boost 目录。

在 x64 开发者终端中运行以下命令。要用 MSBuild 构建主程序，将 xmake 参数换成 msbuild。独立设置程序使用 xmake。

    pwsh -File tools/Build-Distribution.ps1 -Variant xmake
    pwsh -File tools/Test-InstallMode.ps1
    pwsh -File tools/Test-InitialProfile.ps1

安装包和校验文件在 output/archives。构建脚本校验上游安装包、Rime 开发文件和万象 Base 归档，使用官方安装包的运行库及 ARM 组件，重新构建 x86 安装辅助程序，替换两个架构的服务器、设置程序、部署程序和 TSF。解包后逐项验证文件、版本及架构。

预设文件仅取自 output/optional-profile。修改预设时需核对文件清单和 Package-Distribution.ps1 中的摘要。不要从正在使用的 RIME 用户目录打包。预设验证只在独立的临时目录执行。

手动安装会在清理旧版前显示安装选项，预填上次的用户文件夹和语言。更新清单从 0.18.0.8 起传入 /upgrade，沿用已有选项。静默安装 /S 同样沿用已有选项。
