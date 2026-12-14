# 少女前线故事版 · PS Vita

**简体中文** | [English](README.en.md)

本项目是 [haskou/gfl-psvita](https://github.com/haskou/gfl-psvita) 的重构版本，一款非官方的《少女前线》剧情播放器。Python 工具把 `avgtxt` 转成可移植的场景 JSON，C++ / SDL2 运行器在 PS Vita 和桌面上播放。项目不提供原游戏或剧情资源包，请使用自己有权使用的数据。

**演示视频**：https://www.bilibili.com/video/BV1myyTzhEHh

## v1.0：相对上游的变化

比较基线：[haskou/gfl-psvita `dadbb04`](https://github.com/haskou/gfl-psvita/tree/dadbb0429b360bde12cbdccef9866524212dae41) · [代码差异](https://github.com/ATSPwang618/gfl-psvita-RE/compare/dadbb0429b360bde12cbdccef9866524212dae41...v1.0)。
上游已实现 `avgtxt` → JSON、960×544 SDL2 播放器、分层剧情选择、存档与已读、回顾、自动播放、剧情分支及可寻址 `data.gfpak`。这些是本项目继承的基础，不是 v1.0 新增功能。

| 方面 | 本重构的新增与优化 |
|---|---|
| 安装与数据 | 增加独立运行器 VPK `GFLVN0002`，从 `ux0:data/GirlsFrontline/` 读取外置数据；缺失或不匹配时显示中英双语提示。保留另一个 `GFLVN0001` 本地打包流程。 |
| 中文与界面 | 增加中文数据导入与打包工具、中文字体与分页处理。重做标题和列表，移除搜索框，增加轻量选中动画、各主要页面按键提示及灰色加载页；支持自定义标题图、渐变开场图、可跳过 OP 和循环标题音乐。 |
| Vita 性能 | 为兼容素材增加 BC1/BC3（DXT1/DXT5）纹理与图像回退，缓存列表背景、按需分页、内存缓冲字体，复用解码音效并沿当前分支预读音频。未完成的预读与首次解码仍可能阻塞。 |
| 诊断与资源预算 | 异步输出 CatLog/VitaDeck 实时日志，不在 Vita 写日志文件。启动一次性请求 444/222/222/111 MHz，VPK 请求 +109 MiB MAIN 模式；不增加 CDRAM。 |
| 工程组织 | 分离运行器、导入和打包工具，补齐双语技术手册与截图；扩展既有 GitHub Actions，增加原生回归测试和启动媒体备份检查。 |

**验证范围：**已在真机观察到先前测试版的 VitaDeck 日志和剧情加载；发布包通过构建及桌面回归验证。`v1.0` 不代表所有剧情、素材或真机性能都已验收，也不附带原游戏剧情数据。

## 项目截图

![主菜单：标题背景、剧情分类与底部按键提示](docs/screenshots/story-menu.jpg)

| Vita 主屏气泡 | LiveArea 启动页 |
| --- | --- |
| ![Vita 主屏显示少女前线故事版气泡](docs/screenshots/home-bubble.jpg) | ![少女前线故事版 LiveArea 启动页](docs/screenshots/livearea.jpg) |

| 开场画面 | 中文剧情 |
| --- | --- |
| ![少女前线开场画面](docs/screenshots/opening.jpg) | ![中文对白、立绘和按键提示](docs/screenshots/dialogue.jpg) |

## 在 Vita 上使用

1. 从 [v1.0 Release](https://github.com/ATSPwang618/gfl-psvita-RE/releases/tag/v1.0) 下载并安装 `GFLVN0002-v1.0.vpk`（Vita 版本 `01.00`，气泡名称「少女前线故事版」）。
2. 把同一份本地数据包的 `manifest.json`、`chapters.json`、`pack_index.json`、`data.gfpak` 放在 **`ux0:data/GirlsFrontline/`** 根目录。不要再套一层文件夹。
3. 可选：同目录放入 960×544 的 `title.jpg`，并将仓库里的 [`data/startup/`](data/startup/) 复制为 `ux0:data/GirlsFrontline/startup/`，启用开场图、OP 和标题音乐。文件名、转换方法和升级注意事项见[技术手册](docs/guides/vita.zh-CN.md)。

已使用上述数据目录的 `GFLVN0002` 安装可以直接覆盖 VPK，不用重传剧情包。另一个打包流程使用 `GFLVN0001`，不要混用它的安装目录和存档。

启动时若数据缺失、格式错误或文件不匹配，会显示中英双语提示图。按 ○ 退出，按图中路径放好文件后重新启动。

本地参考包 `data/GFLVN0001/` 来自上游项目 [haskou/gfl-psvita](https://github.com/haskou/gfl-psvita)，仅用于本地构建与数据导入。本仓库不上传或分发该参考包，也不随新版 VPK 打包。

## 操作

| 页面 | PS Vita |
|---|---|
| 主菜单 / 列表 | 方向键选择，× 确认，○ 返回上一级（主菜单无上一级），□ 切换当前可标记条目的已读状态 |
| 剧情 | × 继续，□ 回顾，△ 自动，○ 隐藏 / 恢复界面，START 返回菜单 |
| 剧情选项 | 方向键选择，× 确认，START 返回菜单 |
| 回顾 / 剧本 | 方向键滚动，○ 关闭；点剧情工具栏可打开剧本 |
| OP | 触摸前屏或按 ○ 跳过；静态开场图不可跳过 |

确认进入剧情后，会短暂显示灰底「正在加载剧情…」，直到首个剧情画面就绪。

底部只显示当前页面可用的按键；剧情界面隐藏时提示也一起隐藏。桌面可用方向键、Enter / X、Esc、S（已读）、L（回顾）和 A（自动）。

## 构建与开发

- [技术手册](docs/guides/vita.zh-CN.md)：Vita / 桌面构建、本地导入、启动媒体、DXT 和故障排查。
- 在根目录执行 `python -m pip install -e .` 和 `python tests/run.py`。需要本地语料的检查在缺少依赖时标为 `SKIP`，不代表完成了全语料或真机验证。

启动时一次性请求 CPU / GPU / BUS / XBAR 为 **444 / 222 / 222 / 111 MHz**。运行中不持续设频，便于 PSVshell 覆盖；实际频率以真机读数为准。

## 实时日志与内存

运行器通过后台有界队列输出 `[GFLVN]` 日志，供已配置的 CatLog → VitaDeck 接收。默认包含启动、数据包检查、频率、内存和剧情加载阶段；无需开启文件日志。没有接收端也不需要等待网络连接。

VPK 请求 `ATTRIBUTE2=12`（+109 MiB MAIN 模式），newlib 堆配置为 320 MiB；这不是增加 CDRAM，也不代表全部内存可供纹理缓存使用。[接收方式与验证限制](docs/guides/vita.zh-CN.md#6-vitadeck-日志与扩展内存)。

## 仓库目录

```text
runtime/                  C++ / SDL2 运行器、字体、LiveArea 与补丁
src/gflvn/                Python 剧情解析和场景转换
tools/
├── importers/            剧情、素材、活动图与章节树导入
├── packaging/            数据包、开场媒体与 BC 纹理转换
├── vita/                 VitaSDK、SDL2 BC 和 VPK 构建
└── docker/               素材工具与 Vita 构建的容器环境
tests/
├── unit/                 Python 单元测试
├── runtime/              运行器、输入和打包约定检查
├── corpus/               需要本地语料的完整性检查
└── golden/               测试参考数据
docs/
├── guides/               当前中英文技术手册
├── screenshots/          本页使用的截图文件
└── history/              历史开发计划
data/                     开场媒体备份；GFLVN0001 本地参考包不纳入 Git
assets/                   导入生成的资源（不纳入 Git）
research/                 本地上游数据和工具源码（不纳入 Git）
build/                    构建产物和验证日志（不纳入 Git）
```

项目原始代码采用 [MIT](LICENSE)。游戏素材、截图中呈现的内容、名称和商标仍归各自权利人所有；第三方组件与字体见[许可说明](THIRD_PARTY_NOTICES.md)。
