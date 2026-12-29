# AGENTS.md — C++20 协程《三国杀》引擎与流式 Web 前端项目规范

本文件是所有 Coding Agent（Copilot / Claude / Cursor 等）在本仓库工作的**最高架构约束**。任何代码生成、重构或功能迭代均须严格遵守以下不变量，禁止私自降级架构或引入临时妥协方案。

---

## 1. 项目定位与核心技术栈
- **核心引擎**：纯 C++20 无栈协程状态机，零第三方 C++ 依赖，确定性执行（`uint32_t seed` + Event Sourcing）。
- **构建与版本管理**：CMake 双目标构建（Native `sgs_cli` + Emscripten `sgs_wasm`）+ Git 分阶段提交 + **强制 `pre-commit` 测试门禁钩子**。
- **前端方案**：Emscripten (`embind`) 编译为 WASM + **原生现代 Web DOM**（纯 GPU 合成层 60/120fps 动画，全设备流式自适应）。

---

## 2. 核心架构不变量（严禁破坏）

### 2.1 协程模型：纵向嵌套 vs 横向调度
- **纵向插入结算（全部用 `co_await` 嵌套）**：出牌、目标指定、无懈可击套娃、判定与改判、伤害、濒死求桃、阵亡，全部实现为返回 `Task<T>` 的协程。
- **横向流程控制（严禁协程套娃或硬跳）**：
  - 额外回合（如【连破】、【放权】）必须压入顶层 `game_loop()` 维护的 `extra_turns` 栈，**禁止**在技能内直接 `co_await run_turn()`。
  - 跳过阶段（如【乐不思蜀】、【克己】、【突袭】）必须通过修改 `Phase` 阶段队列/跳过标记实现。
- **协程安全**：
  - `Task<T>` 必须使用**对称转移（Symmetric Transfer）**，防止深层嵌套爆栈。
  - 必须通过 RAII 管理 `std::coroutine_handle`，保证对局提前结束时所有挂起帧安全 `destroy()`，无泄漏、无悬空访问。
  - **严禁**使用 C++ 异常（`throw`/`catch`）控制游戏流程。

### 2.2 渲染与交互完全解耦（`IRenderer`）
- 引擎核心（`include/sgs/`）**严禁**包含 `<iostream>` 或任何 UI/平台相关代码。
- 引擎只对外输出三类数据：
  1. 只读快照 `GameSnapshot`（绝不向 UI 暴露内部 `Player*` / `Card*` 裸指针）。
  2. 事件流 `RenderEvent`（`std::variant`：出牌、伤害、技能、判定、阶段、阵亡、战报）。
  3. 异步请求 `ActionRequest`（挂起协程，等待外部调用 `engine.submit_response(ActionResponse)` 唤醒）。

### 2.3 回合限时与无限时机制
- **默认模式为无限时（Unlimited）**，可配置切换为限时模式（如 15s / 30s）。
- 引擎内部**禁止**创建任何定时器线程或阻塞等待。限时逻辑完全由宿主/前端在收到 `on_request(req)` 时计时，超时后直接提交 `engine.submit_response(engine.make_default_response(req))` 唤醒协程。

### 2.4 确定性与录像回放（Event Sourcing）
- 引擎内所有随机行为必须唯一来源于 `std::mt19937`（由外部传入 `seed` 初始化），严禁调用 `rand()` 或 `std::random_device` 污染对局确定性。
- 录像仅保存 `seed`、武将座次、规则配置与 `ActionResponse` 序列；回放时以相同 `seed` 重演，最终状态必须与原对局 100% 一致。

### 2.5 AI 低耦合约束
- `IAIController` 只能读取只读的 `GameSnapshot` 和 `ActionRequest` 并返回合法的 `ActionResponse`，**禁止**偷窥引擎私有牌堆或直接修改 `Player` 状态。

---

## 3. 为未来脚本化预留的 4 条红线（Script-Ready Boundaries）

项目后期将接入轻量级脚本引擎（Lua 5.4 或 QuickJS）托管扩展包与 DIY 技能。当前原生编写标准版与军争篇时，必须严格守住以下边界：
1. **ID 句柄化**：引擎暴露给 `ISkill` 的操作接口一律优先使用整型句柄（`seat_id`、`card_id`），避免直接传递裸指针。
2. **原子门面收口**：技能逻辑**禁止**直接操作 `player.hand.push_back()` 或 `player.hp -= 1`；所有状态变更必须通过 `GameEngine` 提供的原子方法（`draw_cards`、`discard_cards`、`move_cards`、`apply_damage`、`lose_hp` 等）执行。
3. **异步交互统一**：技能内所有需要玩家决策的挂起点，必须统一通过 `co_await eng.request_action(req)` 完成，以便未来用 `ScriptSkill` 桥接 Lua `lua_yieldk` 或 JS `async/await`。
4. **数据与逻辑分离**：牌库定义（花色/点数/牌名/类型）与武将基础定义（ID/名称/势力/体力上限/技能名列表）保持纯数据注册，不与结算分支混写，方便未来导出为 JSON 配置。

---

## 4. 编码规范与硬性禁令
- **C++ 标准**：严格遵循 **C++20**（兼容 GCC 13+ / Clang 16+ / MSVC），禁止使用 C++23 特性，禁止引入第三方 C++ 库。
- **零警告**：Native 目标必须开启 `-Wall -Wextra -Werror` 并零警告通过。
- **零占位符**：严禁留下 `// TODO`、`// 简化处理`、空实现函数，或“只注册武将名/牌名不实现对应效果”。
- **扩展包钩子保留**：引擎核心数据结构需保持对后续扩展的兼容字段（`DamageNature`: Normal/Fire/Thunder、`bool chained`、`bool face_down`、武将牌上标记牌堆 `piles`、`extra_turns`、完整 `Timing` 枚举）。

---

## 5. 前端渲染、性能与代码风格规范（`web/`）
- **技术选型锁定**：核心 UI 必须使用 **现代 Web DOM**，**严禁**改用 WebGL / WebGPU / PixiJS / Laya 等重型 Canvas 游戏引擎来绘制卡牌与文字（避免中文字体发糊与自适应地狱）。若后期需要战斗粒子特效，仅允许在最顶层叠加 `pointer-events: none` 的透明 `<canvas>` 特效层。
- **60/120fps 合成层红线**：
  - 卡牌移动、扇形展开、选中上浮、受击震动、技能高光**只允许**动画化 `transform`（`translate3d`/`scale`/`rotate`）和 `opacity`，配合合理的 `will-change`。
  - **严禁**对 `left`、`top`、`width`、`height`、`margin` 做动画，杜绝高频布局重排（Reflow）。
- **事件消费**：WASM 抛出的 `RenderEvent` 队列必须由前端在 `requestAnimationFrame` 中批量、平滑消费，避免阻塞主线程。
- **全设备流式布局**：使用 CSS Grid/Flexbox + `100dvh` + `clamp()` 响应式缩放，兼容桌面宽屏、平板、手机竖屏与横屏，无滚动条溢出、无按钮遮挡。

### 5.1 文件组织与架构分层（强制）
- **单文件前端**：前端逻辑必须保持在 `web/app.js` 单文件内，**禁止**擅自拆成多个 JS 模块/文件；样式集中在 `web/style.css`，页面入口为 `web/index.html`，资源映射为 `web/asset_map.js`。
- **ES6 class 封装**：核心职责必须用 class 承载，禁止继续堆叠全局 function 面条代码：
  - 服务类：`GameState`（对局/界面状态与重置方法）、`GameBridge`（WASM JSON 桥接适配）、`SettingsStore`（设置规范化、持久化、表单同步）；
  - 展示模板类：`SgsTemplates`（身份、判定角标、阶段、体力色阶、手牌数、角色框等纯模板）；
  - 无状态、可独立测试的数学/布局/动画计算可保留为纯函数工具，但不得把有生命周期或状态的 UI 逻辑写成散落全局函数。
- **原生 Web Components**：可复用 UI 组件必须用 `class XxxElement extends HTMLElement` + `customElements.define('sgs-xxx', ...)` 封装，当前组件包括：
  - `<sgs-seat>`（牌桌角色框：模板、立绘降级、状态类、点击委托）；
  - `<sgs-card>`（手牌/出牌轨道/弃牌/选牌浮层共用牌面，保留键盘可访问性）；
  - `<sgs-event-feed>`（战报流渲染、条目裁剪、滚动与计数）；
  - `<sgs-pile-badges>`（田/不屈/化身等牌堆角标与悬停详情）；
  - `<sgs-chain-overlay>`（横置实体 SVG 锁链与选目标虚影/解除连环预览）。
- **组件约定**：默认使用 **light DOM** 复用全局设计令牌、样式与既有 DOM 契约；组件通过 `configure()` / 属性 setter / 静态工厂创建，生命周期用 `connectedCallback()`；覆盖层必须 `pointer-events: none`；禁止内联事件属性（`onclick=` 等）与重复绑定持久节点监听器；新增组件必须同步更新 `web/index.html` 与 `ASSET_VERSION` 缓存版本号。

### 5.2 命名、语法与可维护性
- 类名用 `PascalCase`，自定义元素标签用 `sgs-kebab-case`，方法与变量用 `camelCase`，常量用 `UPPER_SNAKE_CASE`，组件内部字段用 `_camelCase`。
- 使用 `const` / `let` 与严格相等 `===`，禁止 `var`；JS 使用 2 空格缩进、单引号与分号；HTML 模板优先用模板字符串，动态文本必须经 `esc()` 转义或 `textContent` 写入，禁止拼接未转义的引擎/用户文本。
- 所有 WASM 调用必须经 `GameBridge` 的语义方法（`initGame` / `submit` / `snapshot` / `pending` / `events` / `beginReplay` 等），禁止在业务代码里直接调用底层 `*Json` 原始接口；状态重置优先调用 `GameState` 方法。
- 除 `?laneDebug=1` 门控的 `window.__sgsLane` 自动化钩子外，禁止新增全局变量/全局函数；禁止引入前端框架、打包器或第三方运行时依赖。

### 5.3 CSS 与视觉风格
- 延续暗墨金古风设计令牌（`--gold-bright`、`--ink`、`--shadow-md` 等），类名使用语义化 kebab-case；优先复用现有组件类，不重复造样式。
- 动态几何只通过 CSS 自定义属性（如 `--tx`、`--ty`、`--card-w`）或 `transform` 驱动；禁止用 JS 逐帧写 `left/top/width/height` 做动画。
- **严禁对卡牌插画使用 `hue-rotate` / `sepia` / `saturate` 等染色滤镜**；属性杀必须使用本地无名杀官方素材（当前为 `sha.png` 原图 + 官方属性牌名色/微标，禁止拿闪电/火攻等其他牌图顶包），所有手牌共用宣纸羽化遮罩 + `mix-blend-mode: multiply` 质感。
- **横置铁索必须严格水平横跨角色框**（`0deg`、高度约角色框 12%~16%、纤细暗银/青铁金属质感、位于中下部避开人脸），禁止斜向或粗笨黑灰圆环；选目标虚影复用同一条水平铁链。
- 交互控件必须有可见焦点/悬停反馈与 ARIA 语义（如手牌 `role="button"`、`aria-pressed`、键盘 Enter/Space 可操作）；覆盖层与装饰 SVG 必须 `aria-hidden="true"` 且不拦截点击。

### 5.4 前端验收（每次改动必跑）
- 修改 `web/` 后必须跑通：组件化验收、铁索/属性杀回归、扩展包回归、军争回归，确保零控制台错误、零资源 404；若改动 C++/桥接层，同步重建 WASM 并跑 Native `--selftest`。
- 保留既有测试依赖的 DOM 选择器/类名/ID 契约；确需调整时同步更新验收脚本，不得通过删断言掩盖回归。

---

## 6. 分阶段范围控制（严禁越界开发）
- **阶段 1（当前核心）**：标准版全量（108 张牌 + 25 武将与全部技能）、Native CLI + `--selftest`、内置 AI、录像导出/回放、默认无限时/可切换限时、Emscripten WASM + 流式 Web 前端。
- **阶段 2（原生内建补全）**：军争篇（EX 52 张牌、属性伤害、铁索连环传导、酒、藤甲/白银狮子/古锭刀/朱雀羽扇等），待阶段 1 稳定后实施。
- **阶段 3+（脚本化扩展）**：接入 Lua 5.4 / QuickJS 脚本引擎，逐步迁移并实现风、火、林、山扩展包及热加载 DIY 生态。

*除非用户明确要求进入下一阶段，否则禁止提前实现未到阶段的扩展包武将或引入脚本 VM。*

---

## 7. Git Pre-Commit 门禁钩子规范（强制生效）
- 仓库必须包含受版本控制的钩子脚本：`.githooks/pre-commit`（POSIX `#!/usr/bin/env bash`，带可执行权限 `chmod +x`），并在初始化仓库时通过 `git config core.hooksPath .githooks` 启用。
- **钩子执行逻辑**：
  1. 每次 `git commit` 触发时，自动执行 Native 增量构建：`cmake -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build -j`。
  2. 构建成功后，自动执行全量自测：`./build/sgs_cli --selftest`（兼容 Windows 下的 `./build/Release/sgs_cli.exe` 或 `./build/sgs_cli.exe`）。
  3. 仅当编译零错误/零警告且所有自测用例全部 PASS（退出码为 0）时，才放行 commit；任意一步失败则立即以非零状态码中止提交并打印失败原因。
- **严禁绕过**：Agent 在任何情况下均**禁止**使用 `git commit --no-verify`（或 `-n`）跳过钩子检查。

---

## 8. 构建、Git 与闭环验收工作流（每次提交前必跑）

任何代码修改完成后，Agent **必须**按以下顺序亲自执行完整验证，全部通过后方可汇报完成：

1. **启用 Git 钩子（首次初始化或克隆后）**：
   - 执行：`chmod +x .githooks/pre-commit && git config core.hooksPath .githooks`
2. **Native 构建与全量自测**：
   - 执行：`cmake -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build -j`
   - 执行：`./build/sgs_cli --selftest`
   - 必须覆盖：108 牌与 25 武将数量断言、多层嵌套结算+濒死求桃、无懈可击套娃、判定与改判（鬼才+天妒）、转化技与装备特效、AI 完整对局、录像重放最终快照一致性校验，退出码必须为 0。
3. **WASM 构建验证**（若环境已安装 Emscripten）：
   - 执行：`emcmake cmake -B build-wasm -DCMAKE_BUILD_TYPE=Release && cmake --build build-wasm -j`
   - 确认 `web/` 下正确输出 `sgs_wasm.js` 与 `sgs_wasm.wasm`。
4. **Git 提交验证**：
   - 确认 `.gitignore` 已排除 `build/` 与 `build-wasm/`。
   - 执行 `git status` 检查工作区干净后，正常执行 `git commit`（由 `.githooks/pre-commit` 自动门禁放行，禁止 `--no-verify`）。
