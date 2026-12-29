# 三国杀规则引擎

一个以 **C++20 无栈协程** 实现的《三国杀》规则引擎，配套 Native CLI、内置 AI、Event Sourcing 录像回放，以及基于 Emscripten WASM + 原生 Web DOM 的浏览器前端。

引擎核心不依赖任何第三方 C++ 库：所有结算通过 `co_await` 纵向嵌套，随机行为来自 `std::mt19937`，回合、额外回合、阶段跳过等横向流程由顶层状态机统一调度。

## 功能概览

- **标准版**：108 张牌、25 名武将及全部技能，包含嵌套结算、濒死求桃、无懈可击套娃、判定/改判、装备特效、转化技与主公技。
- **军争篇**：EX 52 张牌合并为 160 张军争牌库；属性伤害、连环传导、酒、火攻、兵粮寸断、铁索重铸、藤甲/白银狮子/古锭刀/朱雀羽扇等装备，以及主公击杀忠臣的奖惩。
- **扩展武将包**：风、火、林、山各 8 名，共 32 名扩展武将（默认与标准版合计 57 名）；支持 `GameConfig::expansionMask` 与 Web 设置面板按包开关。
- **扩展底层原语**：翻面（`turnedOver`）、体力流失（`loseHp`）、拼点（`pindian`，含战报与亮牌事件）、武将牌上的牌堆（`piles`，如“田”“不屈”“化身”）、限定技/觉醒技与技能动态增删。
- **录像回放**：保存种子、座位、牌库模式、扩展包掩码与 `ActionResponse` 序列；回放校验快照摘要一致。
- **Web 前端**：原生 DOM 流式自适应界面，支持立绘、牌堆角标、翻面视觉、拼点动画、化身选技能与蛊惑质疑交互等。

## 风火林山扩展武将

| 扩展包 | 武将 |
| --- | --- |
| 风 | 夏侯渊、曹仁、黄忠、魏延、小乔、周泰、张角、于吉 |
| 火 | 典韦、荀彧、卧龙（诸葛亮）、庞统、太史慈、庞德、袁绍、颜良文丑 |
| 林 | 徐晃、曹丕、孟获、祝融、孙坚、鲁肃、董卓、贾诩 |
| 山 | 张郃、邓艾、姜维、刘禅、孙策、张昭张纮、左慈、蔡文姬 |

## 目录结构

```text
include/sgs/      引擎核心头文件（类型、牌堆、技能、快照、录像、扩展包接口）
src/              引擎实现、标准/军争/扩展技能、AI、录像与 CLI
scripts/          本地规则集抓取与无名杀美术资源同步脚本（可选）
web/              Web 前端（index.html / app.js / style.css / asset_map.js）与 WASM 产物
docs/             规则审计文档（本地规则集镜像不入库）
.githooks/        Git 预提交钩子（Native 构建 + 全量自测门禁）
AGENTS.md         项目架构约束与开发规范
```

## 构建要求

- CMake ≥ 3.20
- 支持 C++20 的编译器：Windows 上使用 MSVC（`/W4 /WX`），GCC/Clang 使用 `-Wall -Wextra -Werror`
- 构建 WASM 时需要 Emscripten（`emcmake` / `em++`）
- 运行 Web 页面只需要任意静态 HTTP 服务器（Python 自带的 `http.server` 即可）

## 构建与运行

### Native CLI

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release -j 4
```

Windows 下可执行文件位于 `build/Release/sgs_cli.exe`，Linux/macOS 为 `build/sgs_cli`。

```bash
# Windows PowerShell
.\build\Release\sgs_cli.exe --selftest

# Linux / macOS
./build/sgs_cli --selftest
```

自测当前共 **957 项检查**，覆盖标准/军争/扩展牌与武将、五大底层原语、风火林山 32 将逐项断言、AI 完整对局与录像回放一致性。

交互式命令行示例：

```bash
./build/sgs_cli --seed 20261227 --players 5 --hero caocao
./build/sgs_cli --ai --players 5 --seed 42
./build/sgs_cli --help
```

### WASM 与 Web 前端

安装并激活 Emscripten 环境后：

```bash
emcmake cmake -G Ninja -B build-wasm -DCMAKE_BUILD_TYPE=Release
cmake --build build-wasm -j 4
```

构建产物会输出到 `web/sgs_wasm.js` 与 `web/sgs_wasm.wasm`。

在 `web/` 目录启动静态服务器：

```bash
cd web
python -m http.server 8790 --bind 0.0.0.0
```

然后通过浏览器访问：`http://127.0.0.1:8790/`。

### 局域网访问

同一 Wi-Fi / 局域网内的设备可访问 `http://<本机局域网 IP>:8790/`，例如 `http://192.168.3.52:8790/`。

- 启动静态服务器时不要使用 `--bind 127.0.0.1`，否则只监听回环地址，局域网设备无法连接；应使用 `--bind 0.0.0.0`（或省略 `--bind`）。
- 确认本机与访问设备处于同一子网；可用 `ipconfig`（Windows）或 `ip addr` 查看局域网 IPv4 地址。
- 如果 Windows 防火墙开启，需要允许所用 `python.exe` 或 TCP 8790 入站；也可改用已经被防火墙放行的 Python 解释器启动。
- 修改前端资源后如遇浏览器缓存，可在设置或 URL 查询参数中刷新版本号（`web/app.js` 的 `ASSET_VERSION` 与 `web/index.html` 的资源查询串）。

### 前端架构

前端保持单文件 `web/app.js`，不再拆分额外 JS 模块，核心职责通过 ES6 class 与原生 Web Components 封装：

- **服务类**：`GameState`（对局与界面状态 + 选择/事件泵重置方法）、`GameBridge`（WASM JSON 桥接适配器）、`SettingsStore`（设置规范化、持久化、表单同步）。
- **展示模板类**：`SgsTemplates` 统一管理身份猜测、判定角标、阶段提示、体力色阶与手牌数等纯模板。
- **原生 Web Components（light DOM，复用全局样式与设计令牌）**：
  - `<sgs-seat>`：牌桌角色框，封装模板渲染、立绘降级、状态类与点击委托；
  - `<sgs-card>`：手牌 / 出牌轨道 / 弃牌 / 选牌浮层共用牌面组件（支持键盘操作）；
  - `<sgs-pile-badges>`：武将牌上牌堆（田 / 不屈 / 化身）角标与悬停详情；
  - `<sgs-chain-overlay>`：横置实体 SVG 铁锁链与选目标虚影/解除连环预览；
  - `<sgs-event-feed>`：战报流渲染、条目上限裁剪与计数同步。

### GitHub Pages 部署

仓库根目录提供静态入口 [index.html](index.html)，会跳转到 `web/index.html`：

- 入口页自动跳转并保留查询参数与 hash（如 `?laneDebug=1`）；
- 前端脚本与 WASM 使用相对路径，兼容项目站点 `https://<username>.github.io/<repo>/` 与用户站点根路径；
- `web/assets/` 美术素材目前仍在 `.gitignore` 中不入库（等完美版再纳入），`.nojekyll` 也不入库；未同步素材时页面会走暗金/无立绘降级样式，不影响核心游戏逻辑。

部署步骤：

1. 将仓库推送到 GitHub（默认分支 `main`），确认 `index.html` 与 `web/` 已在仓库中；
2. 如需展示完整立绘/卡图，请在发布前于本地运行 `scripts/sync_noname_assets.py` 并将生成的 `web/assets/` 随部署分支/制品一并发布（当前主分支不追踪它）；
3. 打开 GitHub 仓库 **Settings → Pages → Build and deployment**，Source 选择 **Deploy from a branch**；
4. Branch 选择 `main`、目录选择 `/`（root），点击 **Save**；
5. 等待 Actions 中的 `pages build and deployment` 完成，访问 `https://<username>.github.io/<repo>/` 即可。

本地可用仓库根目录的静态服务器验证入口跳转：`python -m http.server 8766 --bind 0.0.0.0`，然后访问 `http://127.0.0.1:8766/`。

## 规则与配置说明

- `GameConfig::expansionMask` 使用位掩码：`ExpansionWind=1`、`ExpansionFire=2`、`ExpansionForest=4`、`ExpansionMountain=8`，默认 `0xF` 全开；设为 `0` 时仅注册标准 25 将。
- Web 设置面板提供“扩展武将包”四个勾选项（风/火/林/山），会随对局配置传给 WASM，并保存在浏览器本地设置中。
- 录像 JSON 会记录 `expansionMask`，保证扩展包开启状态不同的对局可正确重放。
- 规则取舍与核对记录见 [docs/rules_audit.md](docs/rules_audit.md)；离线规则集镜像位于 `docs/lingtianyi_rules/`（仅本地参考，不入库）。
- 架构红线和编码约束见 [AGENTS.md](AGENTS.md)。

## 美术资源

前端立绘与卡牌图使用本地无名杀资源映射：`web/asset_map.js` 维护引擎武将 ID 到 `web/assets/generals/<id>.jpg` 的映射，`scripts/sync_noname_assets.py` 可一键同步标准 25 将、风火林山 32 将立绘与卡牌图。属性杀不采用任何 CSS 染色滤镜，也不拿其他牌图顶包：本地无名杀 `image/card/` 没有独立的火杀/雷杀文件，noname 源码在 `sha` 带 `fire`/`thunder` nature 时默认仍加载 `image/card/sha.png`，并通过 `.card.fullskin.fire/.thunder` 的牌名色与描边区分；同步脚本将官方 `sha.png` 原字节复制为 `web/assets/cards/sha_fire.png` / `sha_thunder.png`，前端严格按 `nature === 'fire' | 'thunder'` 取图并复刻官方牌名色/微标。横置铁索按官方水平横跨样式绘制（本地无名杀无独立 `chain.png`，官方为 DOM/CSS 水平链节）。第三方美术资源位于 `web/assets/`，按 `.gitignore` 约定暂不纳入 Git（等完美版后再纳入）；需要时运行同步脚本一键生成本地素材即可。

## Git 提交流程

仓库通过 `.githooks/pre-commit` 强制执行 Native 增量构建与 `--selftest` 全量自测：

```bash
git config core.hooksPath .githooks
git add <files>
git commit -m "your message"
```

提交时禁止使用 `--no-verify` 绕过钩子。`.workbuddy/` 是本地智能体工作区（日志、临时脚本、截图等），已在 `.gitignore` 中忽略，不纳入版本追踪。
