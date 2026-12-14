# 构建、数据与诊断

**简体中文** | [English](vita.en.md) · [返回首页](../../README.md)

## 1. 安装与数据布局

当前独立构建的安装 ID 是 `GFLVN0002`，版本 `01.00`。VPK 只包含运行器、字体、许可、LiveArea 和数据提示图。安装后，把本地生成的四个必需数据文件放进数据目录：

```text
ux0:data/GirlsFrontline/
├── manifest.json      # 语言、素材 ID 与路径
├── chapters.json      # 分类、章节、故事、分段
├── pack_index.json    # 包内文件偏移和长度
├── data.gfpak         # 场景、图片和音频；直接读取，不解包
├── progress.json     # 自动生成：已读和已开始状态
├── title.jpg         # 可选：960×544 JPEG
└── startup/          # 可选
    ├── splash.png    # 960×544 PNG；淡入 3 秒、停留 4 秒、淡出 3 秒
    ├── op.gfop       # 启动视频帧；触摸前屏或按 ○ 跳过
    ├── op.ogg        # OP 音轨
    └── title.ogg     # 菜单循环 BGM；进入剧情时停止
```

从已使用 `GirlsFrontline` 路径的 `GFLVN0002` 版本升级，只需覆盖安装 VPK。若旧测试版的数据仍在 `ux0:data/GFLVN0002/`，先备份；仅在目标目录不存在时将旧数据目录整体改名，保留 `progress.json`。如果两边都存在，先比对备份，不要直接覆盖。不要修改 `ux0:app/GFLVN0002/` 或原版 `GFLVN0001` 安装。

进入气泡时，运行器先检查 JSON 元数据、包大小、索引范围和章节索引引用。失败会显示 VPK 内置的中英双语提示图，不会播放开场。此检查不读取整个 `data.gfpak`，不能检测所有素材内容损坏。

## 2. 重建运行器

从仓库根目录执行。Vita 构建在 Linux / WSL 上使用 VitaSDK、CMake、Git 和 SDL 依赖。设置 `VITASDK` 为本机实际的 SDK 目录：

```sh
export VITASDK=/opt/vitasdk
sh tools/vita/build_sdl_bc.sh research/SDL build/sdl-bc
sh tools/vita/build_vita_test.sh build/vita-test build/sdl-bc/libSDL2.a
```

SDL 源目录必须位于 `release-2.32.8` 的 `98d1f3a45aae568ccd6ed5fec179330f47d4d356`。脚本从该提交导出源码，在临时目录应用 [BC 补丁](../../runtime/patches/sdl-2.32.8-vita-bc.patch)，不会改动 SDL 源检出或系统 SDK。产物为 `build/vita-test/GFLVN0002-v1.0.vpk`。可将自定义 `sce_sys` 目录作为第三个参数；脚本只复制美术和模板，`param.sfo` 由脚本重新生成。

桌面需要 SDL2、SDL2_image、SDL2_mixer 和 SDL2_ttf 的开发包。可读松散资源或本地包；桌面不走 Vita 的 GXM 压缩上传路径。

```sh
cmake -S runtime -B build/desktop -DCMAKE_BUILD_TYPE=Release
cmake --build build/desktop --parallel
./build/desktop/gflvn build/chinese/pack
```

兼容打包入口 `tools/docker/Dockerfile.vita` 与 `tools/vita/build_vita.sh` 生成 `GFLVN0001`，把用户生成的 `assets/` 数据包嵌入 `app0:`，进度则在 `ux0:data/GFLVN0001/`。这不是当前独立版的升级流程。

## 3. 从本地资源生成剧情包

本地参考包 `data/GFLVN0001/` 来自上游项目 [haskou/gfl-psvita](https://github.com/haskou/gfl-psvita)，仅用于本地构建与数据导入。本仓库不上传或分发该参考包，也不随新版 VPK 打包。

Python 需 3.10 或更高版本。先运行 `python -m pip install -e .`。以下以用户已有的四文件参考包为输入，所有输出留在 `build/`：

```sh
python tools/importers/import_chinese.py --source research/gf-data-ch --english research/gf-data-us \
  --package data/GFLVN0001 --out build/chinese
python tools/packaging/build_chinese_pack.py --reference data/GFLVN0001 \
  --scenes build/chinese/scenes --out build/chinese/pack
```

仅本地参考包 `data/GFLVN0001/` 不纳入 Git；可通过参数指定其他路径。此前导入核对过 `gf-data-tools/gf-data-ch` 的 `c6c763ca71e6f8450232fbd30e26900c51d2c09b` 和 `gf-data-tools/gf-data-us` 的 `301855a36bde4c265f3ede01a9d5fa7dff128354`。`build/chinese/localization-audit.json` 记录匹配、结构差异与资源审计。此前一份导入编译了 3,582 场，93 场事件类型序列不同；这不是逐章语言或演出等价的证明。

英文导入是独立流程：准备本地 `research/gf-data-us` 和可选 `research/gfStory-en`，用 `tools/importers/import_chapter.py --all` 生成场景（可能下载引用的 bundle），再用 `tools/docker/Dockerfile` 环境运行 `tools/importers/extract_assets.py`，最后执行 `tools/importers/build_chapter_tree.py`。`tools/importers/import_event_art.py` 可导入本地活动 Logo 与海报。各脚本用 `--help` 查看参数；完整导入可能移除生成目录中的过期场景，不要将手作数据放进该输出目录。

## 4. 可选启动媒体与 BC1/BC3

可直接使用仓库中的 [`data/startup/`](../../data/startup/)。[Startup media backup](https://github.com/ATSPwang618/gfl-psvita-RE/actions/workflows/startup-backup.yml) 会在相关变更推送到 `master` 时运行，也可手动触发；产物保留 30 天。下载后解压 `startup-backup.zip`，用 `SHA256SUMS` 核对文件，再将 `startup/` 复制到 Vita 数据目录。长期备份保存在 Git 中，Actions 产物过期不影响仓库中的文件。若要制作自己的开场媒体，使用带 FFmpeg 的电脑，输入自己有权使用的 MP4（带音轨）、960×544 PNG 和 Ogg：

```sh
python tools/packaging/prepare_startup.py --video opening.mp4 --splash splash.png \
  --title-music title.ogg --out build/startup
```

复制生成的四个文件到 Vita 的 `startup/`。GFOP 是 640×360 JPEG 逐帧索引，OP 音频独立；缺少可选文件时跳过相应环节。桌面验证不能替代 Vita 上的解码速度或音画同步实测。

DXT 是可选的样本转换，不要批量删除原图。使用支持 DXT1 / DXT5 DDS 输出的 Pillow：

```sh
python tools/packaging/vita_bc.py --pack build/chinese/pack --out build/chinese/bc-pack \
  bg_8 bg_27 spr_npc-helian_0 spr_npc-kyruger_0 spr_m4a1_0 spr_m4a1_3 event_continuum_turbulence_poster
```

BC1 / BC3 纹理按 Vita swizzle 排序，保留逻辑尺寸；带补丁的 SDL2 通过 GXM 上传。未提供或无法加载的 BC 纹理仍走 PNG/JPEG。1024×1024 BC1 的纹理块是 512 KiB，RGBA8888 对应 4 MiB；因为对齐和填充，小素材的收益不一定同样大，BC 文件也可能大于原 PNG。使用 `dxt-audit.json` 查看本次转换；切换包时应同时替换索引和包文件，不混用不同构建的四个必需文件。

启动时只请求一次 CPU 444、GPU 222、BUS 222、XBAR 111 MHz；每个设置调用的返回值和随后读回的频率会输出到控制台。游戏循环、菜单切换及恢复流程都不重设频率，也不修改插件配置。PSVshell 安装与操作以[上游文档](https://github.com/Electry/PSVshell)为准；已安装并启用后，可针对 `GFLVN0002` 使用自己的频率配置。这里只验证了构建和调用位置，插件覆盖及休眠恢复仍需真机测试。

## 5. 运行机制与排查

- **列表**：SDL 渲染目标缓存可见列表，约 90 ms 的选中条过渡与底部提示画在前景。连按时不解码预览，停止移动约 150 ms 后再更新海报 / Logo。后端不支持渲染目标时退回普通绘制。
- **剧情**：确认进入剧情时，先显示灰底加载提示，再读取剧本和准备对白；首帧直接替换提示，不额外等待。解析器产出事件，运行器按场景推进。立绘缺失会尝试同角色的别名 / 表情回退；没有舞台项的旁白不强行添加立绘。分页和绘制使用同一对白可见高度，空对白不会中断后续事件。
- **诊断**：在 `ux0:data/GirlsFrontline/` 创建空的 `profile-assets` 标记并重启，详细素材耗时会发到 VitaDeck，不在 Vita 生成日志文件。DXT A/B 对照仍可使用空的 `disable-bc` 标记，比较同一场景、相同日志设置。
- **验证**：`python tests/run.py` 运行独立测试；缺少本地语料的用例会跳过。`GFLVN_AUTO=1` 可用于桌面场景冒烟测试。桌面构建、VPK 包结构、模拟器和 Vita 真机结果须分别记录。

[截图](../../README.md#项目截图) · [第三方许可与素材归属](../../THIRD_PARTY_NOTICES.md)

## 6. VitaDeck 日志与扩展内存

### 实时控制台日志

本版参考月姬项目的设计，使用独立 C++ 实现：主线程将记录放入固定容量队列，后台线程调用 `sceClibPrintf`；不自行创建网络或日志文件。Vita 上需要已经正确配置 CatLog 和电脑端 VitaDeck，按照各自工具的说明启用接收，筛选 `[GFLVN]`。本项目不修改插件、IP 或 `tai/config.txt`，也不随包分发插件。

播放中超过或达到 50 ms 的慢节点会以 `story-slow-event` / `story-slow-frame` 限频输出。等待玩家按键的时间不计入；脚本特效本身可能有预定耗时。慢帧区分绘制、提交和缓存清理，需要细分素材读取、解码、上传及等待时间时可启用 `profile-assets`。

默认输出启动、数据检查、频率请求与读回、空闲 MAIN/CDRAM、开场、菜单和剧情关键节点，以及音乐加载、缺失素材和异常。`startup-end` 标记开场结束；`menu-open` / `menu-first-frame` 记录列表打开到首帧提交的耗时，`menu-select` / `menu-back` 记录确认和返回。`scene-end` 区分剧情正常结束、返回菜单和退出。上下滚动不会逐次记录。`scene-read` / `scene-prepare` / `first-story-frame` 可用来分离加载阶段；这些是观察值，不是进度百分比。详细素材耗时仍按前文的 `profile-assets` 方式开启。

队列最多 128 条，每条控制台记录少于 900 字节，保留完整 UTF-8 字符并去除控制字符。主线程不等待输出端；满队列或锁竞争会丢弃记录。退出统计包含 `dropped` 和 `write_failures`，关机/崩溃前最后几条不保证送达。接收端阻塞也只作有限时间排空，不应让应用无限等待。没有逐帧日志。

### 剧情共用路径优化（00.23）

进剧情不再提前对整章分页，而是走到对白事件时分页一次；剧本窗口首次打开才生成滚动布局。打字机复用当前页布局和最近一次揭示宽度，静态画面没有新字时不重画。冷音效先整段读取再解码（单次缓冲上限 8 MiB），解码缓存目标为 8 MiB / 48 项，正在播放的音效不被淘汰，因此可能暂时超过缓存目标。背景音乐处理和脚本特效时长不变。

请同场景对比 `scene-prepare` 和 `first-story-frame`。慢帧新增 `stage_ms` / `ui_ms`；`sfx-load` 记录是否命中缓存，开启 `profile-assets` 后也输出快速命中。脚本预定特效应与素材加载卡顿分开判断。

### 字体读取与文本诊断（00.24）

启动时整读两份字体（合计约 8.6 MiB MAIN），各字号使用独立游标共享同一份只读字节。把字形读取移出滚动和剧情绘制路径，不改变字形或字号。`font-source` 区分内存与文件模式；`dialogue-paginate-slow` / `text-raster-slow` 分别报告慢分页、字形光栅化和纹理上传。日志仍只发 VitaDeck。

### 打包音频预读（00.25）

沿当前分支向前查看最多 64 个事件，遇到未选择的分支就停止。后台使用独立的数据包句柄，最多预读一段 BGM（4 MiB）和一个音效（512 KiB）。解码和播放仍在主线程，保留原触发顺序和同步回退。`music-ready` 区分前台剩余读取／等待与解码器初始化；`sfx-load` 记录 `prefetched` 和 `wait_ms`。如到触发点时读取未完成，仍可能等待；音效解码成本未消除。

### +109 MiB MAIN 模式

两条 Vita 打包流程均写入 DWORD `ATTRIBUTE2=12`（`0x0C`），请求扩展 MAIN 内存。代码同时导出强 C 符号：newlib 堆 320 MiB、Sony libc 堆 4 MiB、主线程栈 2 MiB。它为原生映射、线程和服务保留余量，不是把整个 365 MiB 池预占为堆；CDRAM 与 48 MiB 图片缓存预算保持原样。

日志中的 `newlib_heap_bytes` 是配置值；`free_main_bytes` 是独立空闲块统计，不含已被 newlib 预留的堆空间，不能拿它直接当堆剩余。VPK 参数和 ELF 全局变量可在电脑上验证，但系统实际分配、插件传递和休眠恢复必须真机确认。若系统不能满足大堆分配，可能在进入 main 前失败，应用自身日志无法覆盖这个阶段。
