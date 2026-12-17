# LumeCustom

基于开源项目 [HloongDev/Lumedesktop](https://github.com/HloongDev/Lumedesktop)（v1.1.6）定制的 **纯本地、离线、免登录 Windows 桌面美化与壁纸客户端**。

[**前往 GitHub Releases 下载安装包 / 便携版**](https://github.com/7qisui/LumeCustom/releases) · [构建说明](BUILDING.md) · [第三方许可](THIRD-PARTY.md)

## 定制改动（相对原版）

- **纯本地、零联网**：移除账号登录、用户设置、在线官方壁纸库、在线检查/弹窗更新、内置音乐播放（及音乐平台接口）和在线问题反馈链接。
- **首页本地轮播**：去掉"前往"跳转与在线目录，支持本地点击上传或拖拽图片进入首页轮播及单张删除，持久化保存在 `Data/` 目录。
- **自定义界面背景**：在「设置 → 通用 → 界面背景」中支持选择本地图片替代纯黑底色，并提供实时模糊度与暗色遮罩调节；启用后非首页管理页面自动呈半透明磨砂面板。
- **精简桌面组件与灵动岛**：
  - 保留一级模块：任务栏美化、图标隐藏、Dock 栏美化、灵动岛、桌面组件。
  - 保留桌面组件：时间、待办清单、时光、倒数日。
  - 灵动岛：保留外接媒体（Windows SMTC）、待办、时间、倒数日、小工具与日常/消息通知（移除天气与更新提醒）。
- **数据完全隔离**：程序优先写入安装目录/可执行文件旁的 `Data/`（不可写时回落到 `%LOCALAPPDATA%\LumeCustom`），注册表使用 `HKCU\Software\LumeCustom`，不与原版配置冲突。
- **动态视频壁纸（可选）**：静态图片壁纸开箱即用；如需在"我的壁纸"中播放本地视频壁纸，只需将第三方 `mpv.exe` 放入程序同级的 `wallpaper-runtime/` 目录。

## 目录

| 入口 | 内容 |
|---|---|
| [`native-rebuild/`](native-rebuild/) | 客户端源码、资源、测试与构建脚本 |
| [`BUILDING.md`](BUILDING.md) | 编译、测试和安装包生成方法 |
| [`THIRD-PARTY.md`](THIRD-PARTY.md) | 第三方组件与许可 |
| [`SOURCE-REVISION.txt`](SOURCE-REVISION.txt) | 本次源码快照版本与来源 |

## 软件展示

![Lume 桌面组件、启动台与 Dock 界面](showcase/lume-desktop-software-overview.png)

![Lume Dock 交互演示](showcase/lume-desktop-dock-motion.gif)

![Lume 桌面界面交互演示](showcase/lume-desktop-wide-motion.gif)

## 许可

Copyright (C) 2026 Lume 作者

本程序（包括 Lume 作者自己编写的全部代码）按 **GNU Affero General Public License 第 3 版（AGPL-3.0）**
发布，全文见 [`LICENSE`](LICENSE)。第三方组件保留其原有许可，见下文。

你可以按 AGPL-3.0 的条款使用、研究、修改和再分发本程序。本程序不提供任何担保。
AGPL-3.0 第 7 条允许保留商标条款：本授权不包括使用 “Lume” 名称、标志和图标的权利。
分发修改版时，请使用你自己的名称和图标。

程序中包含的第三方组件按各自的许可使用，清单和对应义务见 [`THIRD-PARTY.md`](THIRD-PARTY.md)，
许可原文随代码放在对应目录里（`licenses/`、`*/licenses/`、`*NOTICE*`、`*SOURCES*`）。主要包括：

- Folia Major（AGPL-3.0）：音乐界面的可视化、歌词特效、背景与材质，以及在线音乐协议。
- Mineradio（GPL-3.0）：星河粒子特效（经 Folia 移植）。
- TranslucentTB 2026.1（GPL-3.0）：Windows 11 任务栏核心，源码与 Lume 补丁见
  `native-rebuild/vendor/taskbar-runtime/2026.1/`。
- 以及 Three.js、PixiJS、React、Tiptap、KaTeX、lunar-javascript、OpenCC、nlohmann/json 等宽松许可的库。

不在本仓库里的部分：

- **服务端**（账号、壁纸目录与下载、更新信息）不随客户端分发，不在本源码范围内。客户端连接这些
  服务的地址写在源码里，你可以改成自己的服务。
- **壁纸播放器 mpv**：安装包里的 `wallpaper-runtime/mpv.exe` 是第三方预编译程序（独立进程运行），
  见 `THIRD-PARTY.md` 的 mpv 一节；Lume 自己写的 mpv 插件 `lume-mpv-stream.dll` 的源码在
  `native-rebuild/platform/windows/wallpaper/lume_mpv_stream.cpp`。

## 免责声明

- 本仓库源代码仅供学习、研究与技术交流使用。
- 在线音乐功能仅在用户以**本人的第三方音乐平台账号**登录后，于该账号已有的权限范围内播放内容、读取歌单与歌词，
  仅供个人学习、欣赏使用，不涉及任何商业用途，Lume 亦不以该功能谋取商业利益。
  本项目与相关平台不存在任何合作、授权或从属关系，相关名称与商标归其各自所有者所有。
- 本项目**不提供、也不接受**任何破解、解锁会员、绕过付费、下载或导出受保护内容的功能或代码贡献。
  歌曲、歌词、封面等内容的著作权归其权利人所有。
- 使用第三方服务须遵守该平台的用户协议。因使用本项目导致的账号限制、封禁或其他后果，由使用者自行承担。
- 请勿将本项目用于任何违反法律法规或侵害他人合法权益的用途。基于本项目的修改版本及其使用，由修改者和使用者自行负责。
- 如权利人认为本项目的内容侵犯了其合法权益，请通过 GitHub Issues 联系，我们会在核实后及时处理。
- 本程序按“现状”提供，不提供任何明示或默示的担保，详见 `LICENSE` 第 15、16 条。

## 构建

见 [`BUILDING.md`](BUILDING.md)。
