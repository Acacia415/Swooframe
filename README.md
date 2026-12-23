# 衔帧 Swooframe

<img src="assets/icons/swooframe.png" width="96" alt="衔帧翠鸟图标">

衔帧 Swooframe 是一款面向 Windows 10 / 11 x64 的开源截图与桌面贴图工具。可以把选区钉在屏幕上做对照，也可以添加标注、识别文字、翻译图片、拼接滚动长截图或录制屏幕区域。v3.0.2 使用翠鸟图标，采用 C++20 和 Qt 6，安装后无需配置 Python。

**[下载最新正式版](https://github.com/Acacia415/Swooframe/releases/latest)** · [更新记录](https://github.com/Acacia415/Swooframe/releases) · [反馈问题](https://github.com/Acacia415/Swooframe/issues)

## 安装与升级

在发布页下载 `Swooframe-Setup-<版本号>-x64.exe`。从旧版升级时，保存正在编辑的内容并结束录屏，然后直接覆盖安装即可。若托盘程序仍在运行，可同意安装向导请求它正常退出，或手动退出后点击「重试」。

配置和历史记录默认保存在 `%LOCALAPPDATA%\Swooframe\data`，首次启动时会在新数据目录尚不存在的情况下复制旧版配置和历史记录，原数据仍然保留。也可导入旧版 `.pixconf` 备份。便携模式下，在 `Swooframe.exe` 同目录放置空文件 `portable.flag`，程序将使用该目录下的 `data` 文件夹。

## 默认操作

| 操作 | 功能 |
| --- | --- |
| Ctrl + 1 | 开始截图，框选后可标注、取色、复制、保存或贴图 |
| Ctrl + 2 | 将剪贴板内容贴在桌面上 |
| Ctrl + 3 | 恢复上次关闭的贴图 |
| 截图时按 F1 | 显示或隐藏快捷键提示 |
| Win + 鼠标左键拖动 | 截图并贴图 |
| Win + 鼠标中键拖动 | 截图并复制 |
| Win + 鼠标右键拖动 | 识别并复制选区中的文字 |
| 双击托盘图标 | 打开配置面板，修改快捷键、鼠标手势和外观 |

升级时会保留已保存的快捷键。打开配置面板的「快捷键/动作」，点击输入框后按下新组合键即可更改。清除后该操作不再响应原按键，点击「还原」可恢复上表中的默认值。修改立即生效，关闭配置面板时保存。

中英文 OCR 可使用随包提供的模型在本机运行。翻译和 AI 识别支持本地 Ollama 或自行配置的服务。使用在线服务时，相应的文字或图像会发送到所选服务。

## 源码与构建

Windows 构建入口为 [scripts/build.ps1](scripts/build.ps1)，正式构建使用 `-UseFakeCore OFF`。依赖由 [工具链脚本](scripts/bootstrap-toolchain.ps1) 和 OpenCV、AVIF 准备脚本下载。离线 OCR 模型不随 Git 源码分发，可将正式版安装目录内 `models` 下的三个 ONNX 文件复制到 `runtime/models/`，用于本地测试和打包。

- [src/core](src/core) 包含 DXGI/GDI 抓帧、OCR、图像处理、Media Foundation 录屏及更新服务。
- [src/ui](src/ui) 包含 Qt 界面、选区、贴图、工具栏和设置面板。[src/app](src/app) 负责托盘、快捷键和各服务的装配。
- [scripts/test.ps1](scripts/test.ps1) 运行 GoogleTest 和 QtTest 回归测试。[packaging/stage-release.ps1](packaging/stage-release.ps1) 可配合 NSIS 生成安装包。

项目采用 [MIT 许可证](LICENSE)。依赖及模型见[第三方组件说明](THIRD_PARTY_NOTICES.md)。
