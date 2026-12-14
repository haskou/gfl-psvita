# 少女前线故事版 · PS Vita

**简体中文** | [English](README.en.md)

本项目是 [haskou/gfl-psvita](https://github.com/haskou/gfl-psvita) 的重构版本，一款非官方的《少女前线》剧情播放器。Python 工具把 `avgtxt` 转成可移植的场景 JSON，C++ / SDL2 运行器在 PS Vita 和桌面上播放。项目不提供原游戏或剧情资源包，请使用自己有权使用的数据。

## 项目截图

![主菜单：标题背景、剧情分类与底部按键提示](docs/screenshots/story-menu.jpg)

| Vita 主屏气泡 | LiveArea 启动页 |
| --- | --- |
| ![Vita 主屏显示少女前线故事版气泡](docs/screenshots/home-bubble.jpg) | ![少女前线故事版 LiveArea 启动页](docs/screenshots/livearea.jpg) |

| 开场画面 | 中文剧情 |
| --- | --- |
| ![少女前线开场画面](docs/screenshots/opening.jpg) | ![中文对白、立绘和按键提示](docs/screenshots/dialogue.jpg) |

## 在 Vita 上使用

1. 安装 `GFLVN0002-test.vpk`（本地构建脚本生成，版本号 `00.25`，气泡名称「少女前线故事版」）。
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
