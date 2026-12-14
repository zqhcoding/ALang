# 审计方报告（2026-11-20）：全部问题单修复情况审计 + 11-16 后实现批次审计

> 执行环境：本机 macOS arm64（release 树 `<checkout-release>` + ASan 树 `<checkout-asan>`，均 `build.sh -i` 保状态）+ 临时 worktree（HEAD `4f6573c71` 纯净检出，承载全量套件与 benchmark）+ 远端实机 Windows 主机（Win11/MSVC）与 Linux 主机（Deepin/gcc）。两台远端此前分别自 11-14/11-04 未验证。

## 1. P0 远程验证（用户指令优先执行）：三平台构建全部断裂，被抓获

| 平台 | 状态 | 缺陷 |
|---|---|---|
| Linux 主机（gcc） | **断裂 → 审计方代修后 rc=0** | **#300 断裂 1**：`defb1138c` 把 `ApplyCapabilityFlag` 圈进 `#if defined(_WIN32)\|\|defined(__APPLE__)`，Linux argp 分支（options.cc:601）同调用 → gcc 未声明错误；**#300 断裂 2**：`10f0178c7` 的 `run_cmd.cc` 用 `waitpid` 未 include `<sys/wait.h>` |
| Windows 主机（Windows/MSVC） | **断裂 → 审计方代修后 BUILD_RC=0** | **#300 断裂 3**：`capability.cc` `u8string()` 在 MSVC C++20 分支（lang/CMakeLists.txt:26 平台分支）返回 `std::u8string`，赋 `std::string` → C2440；POSIX C++17 分支返回 `std::string` 故 clang 不暴露 |
| 本机（macOS/clang） | 通过（16:11 干净 HEAD 构建；mtime 比对确证未混入开发方在途改动） | — |

- 三处均为一行级平台宏/include 缺口，审计方按 #170/#209 先例代修（`ApplyCapabilityFlag` 移出平台分支、补条件 include、`PathU8Bytes` 迭代器对归一）并经 Linux 主机/Windows 实机验证；clang-format 干净。#300 单内附完整根因与验证记录。
- **教训**：Linux 验证自 11-04、Windows 验证自 11-14 后未跑，本周约 55 提交（capability/诊断/LSP/compiler 大批次）在三平台积累的断裂与回归无人发现。验证频率规程应回到「每批次三平台构建 + 冒烟」。
- Linux 主机打包步另暴露基建观察项：`build.sh` 依赖 `ldconfig -p` 做依赖可解析性验证，非 root ssh 会话 PATH 无 /sbin 时误报 `Unresolvable ... libssl.so.3`（环境有 libssl3；`PATH=$PATH:/sbin` 后 rc=0）。建议 build.sh 用 `command -v ldconfig || /sbin/ldconfig` 回退或直接以 ldd 结果为准（8-25 引入的旧逻辑，非本周回归，记观察项不立单）。

## 2. 全部问题单修复情况审计（台账核对 + 验收）

### 2.1 验收完成（3 张）

| # | 处置 | 证据 |
|---|---|---|
| #291 | **resolved**（已修未录 → 验收补录） | `6aa3e9d82`（11-17）已补 SetAttr 桩；ASan 同等编译直跑 rc=0、15 cases PASS；档案 `tofix_issue_291_resolved.md` 补建（与 #282 同款模式） |
| #288 | **resolved**（完成确认） | `7f3c9a7a1` 运行时副本 bin/ 单一化；ASan 树 `--only logging,http,socket` 三轮 91/91+91/91+75/75 全绿（原「无任何运行环境可跑」的问题消除） |
| #296 | **closed（invalid——误诊）** | 单内前提「`1 + "s"` 静默拼接」被证伪：本机 release+ASan 双构建 × {int+str, str+int, float+str, `+=`, JIT off} 全形态抛 `[AL3001] TypeError`；`git log -S` 证行为自 `037a59593`（09-11 #16 修复）持续至今；守卫注释失实（85a9ab3dd）同批修正，`.expected` 基线未动。疑似立单方使用陈旧二进制——立单前二进制身份核验应入规程 |

### 2.2 台账漏登补齐

- summary.md 补 **#293–#299** 七行（11-17..11-19 登记漏录）；README.md 进度表补本轮行。
- #293（method `__finalize` 不触发）现状复确认：含显式 `gc.collect("cycle")` 后仍不触发，open 维持；#295（list 下标 JIT 封存）`--jit-dump` 0 条 list 下标 trace 现状一致，open 维持。

### 2.3 开放单本机复验

| # | 结果 |
|---|---|
| #285 | ASan 直跑 + **10/10 采样全绿**（11-14 登记的 rcAudit 窗口扰动零复现；按 #134 先例待第二平台会话定论） |
| #221 | `AL_GC_CYCLE=0 AL_GC_THRESHOLD=1` ASan **8/8 干净**（累计 46+ 轮零复现） |
| #268 | 未回收驻留形态与前测一致（整 dict 3 只 / str 1.8 万，有界恒定，无恶化），open 维持 |
| #264 | **Linux 主机实机新增同族问题**：单 worker `AL_CO_MN=0` rc=139 SIGSEGV（dump 无符号，待开发方带符号复跑）；范围从 Windows 主机专属扩为双平台，单内补录 |

## 3. 本周实现批次审计（11-16..11-20，~55 提交）+ 审计方主动搜寻新缺陷

### 3.1 capability/执行治理攻击面（新特性批）

| 探针项 | 结果 |
|---|---|
| 默认拒绝矩阵（`--permission`） | **7/7 全过**：fs.read/fs.write/net.connect/env.read/spawn/eval/gc.collect 全部可捕获 CapabilityError，`.capability` 属性正确 |
| fs 路径边界 | **6/6 全过**：sibling 前缀陷阱（allowdir vs allowdirx）、`..` 逃逸、symlink 逃逸、直接越界全堵（`weakly_canonical` 访问时解析 + 尾分隔符前缀比对设计正确） |
| 优先级/收窄 | **3/3 全过**：`-A` 不能复活 `--no-fs-read`；`capability.revoke` 收窄未门控运行；`--no-eval` solo 资源门保持开放 |
| 配额 | `--max-output-bytes` 抛 BudgetExceededError ✓；`--max-coroutines` 生效（spawned=3）但抛裸 RuntimeError → **#304**（异常族不一致） |
| audit 模式 | 按设计工作（violation 记 stderr、执行继续） |
| `--capability-scan` | 静态可见形态正确产出；动态派发（`m.op(path)`）产出**空清单** → **#303**（与 §20.10「超集近似」相悖的静默欠近似通道） |

### 3.2 新立缺陷单（#300–#310，10 张）

| # | 风险 | 一句话 |
|---|---|---|
| #300 | **高** | 三平台构建断裂（gcc ×2 + MSVC ×1），审计方代修并实机验证 |
| #301 | 中 | 参数注解运行时校验只做容器形态不做元素类型（`list[int]` 收 `["a"]` 放行），与 §3.3.4 承诺不符；守卫 `test_param_container_runtime_depth.al` 已入库 |
| #302 | **高** | **安全标志错位 fail-open（校验失效时放行）**：安全标志置于脚本路径后被静默丢弃，门控完全失效 rc=0。审计方探针三次自踩，坐实其危害；与未知标志响亮 rc=1 不对称 |
| #303 | 中 | `--capability-scan` 动态派发空清单（静默欠近似） |
| #304 | 低-中 | 配额异常族不一致（coroutines 抛 RuntimeError 而非 BudgetExceededError） |
| #305 | **高** | **cycle 模式 safepoint 入口 DiagRound 空指针 SIGSEGV**：Linux release 5/5 + macOS ASan 3/3 确定性崩（macOS release 0/5、full 模式三构建全绿）；11-16 全绿后的新回归窗口（候选 a984bfe4a/1ae007ce8）；test_gc_module_mode_matrix 四轮红 |
| #306 | 中 | 陈旧 `.alc`（10-14）× 本周编译器演进 = 运行时 TypeError——缓存键缺编译器版本指纹（#278 验收注记的规程债转正为缺陷） |
| #308 | 中 | #283 pty.write str 在 Windows 平台返回 `<unknown>`（11-13 修复从未实机跑过） |
| #309 | 中 | pty.wait 提前返回（0.066s vs 子进程 0.7s 生命周期） |
| #310 | low | canary 守卫 Windows 可移植性三连缺陷——**closed non-issue**（金丝雀本体两平台全等；守卫三修双平台转绿） |

另有 **#277 重开 tofix**：rename-over-open-file 实抛 PermissionError（MoveFileExW 对被占用目标返回 ERROR_ACCESS_DENIED(5) 而非 SHARING_VIOLATION(32)，身份判定落空）。11-11「代码审阅验收」的裁定被实机推翻，**平台错误身份族（#261/#277/#283-pty 平台侧）今后以实机断言为验收门槛**。

### 3.3 诊断大改版漂移（.expected 与固定断言扫描）

- release 全量套件唯一实质漂移：`test_forward_ref_top_level.al` 的 NameError 精确消息断言被 did-you-mean（`0556c7456`）后缀打破。已按漂移同步流程改为前缀断言（语义契约保持、容忍 DX 后缀），实测转绿。**开发方 11-18/11-19 批次未跑全量验证即合入**（11-10 后无全量记录）。
- `al run --json` 契约验证通过（JSON envelope 完整）；`als --gen-stubs --out --llm` / `--check --strict` 通过；LSP/CLI 工具类目全绿。

## 4. 套件与 benchmark 验证

| 项目 | 结果 |
|---|---|
| worktree（release，纯净 HEAD）全量套件 | 主轮 1374/1375（唯一红=已修漂移断言）+ single 1343/1344 + forced-parallel 1343/1343 + stress 280/280 + GC 三模式轮 75/75 ×3（cycle/full/stress/**full-forensics 75/75，release 环境健康**）——除已修漂移外全绿 |
| ASan 树 `--only gc` 六模式轮 | 主 71/72 + single 71/72 + forced 71/72 + stress 72/72 + cycle 71/72 + **full-forensics 64/72**——全部红 = #305（mode_matrix ×5）+ #292（full-forensics 八项族，与 11-16 状态一致） |
| Linux 主机聚焦套件（--fresh，7 轮） | 446/447 + 445/447 + 446/447 + 176/176 + GC 轮——唯一双红 = #305（mode_matrix，4 轮）+ #264（wait_chain single-worker）；其余全绿 |
| Windows 主机聚焦套件（fs/gc/coroutine/pty/module） | 稳定失败集 = #277 重开 + #308 + #309（+ canary 三连修前）；修复后 canary 双平台转绿；#134/#133 flake 按既有记录 |
| ASan 树 logging/http/socket（#288 验收） | 91/91 + 91/91 + 75/75 全绿 |
| ASan 树 mem_suite | **27/29**——双 FAIL_BUDGET = intern_key_escape + deep_return_forest（600s 预算击穿 / SWEEPKEEP "holder island rooted outside the mark roots" 同签名）= **#292 的 mem 侧问题与 11-16 状态一致**（11-14 基线 3fbae846d 该两项为绿 → 窗口回归 11-14..11-16 在 HEAD 持续）；exception_churn PASS（#281 的修复效果维持） |

## 5. benchmark（worktree release，`--al-only --c-only`，对照 baselines.md 最新 M4 表）

正确性全匹配 C、**无回归**：conv_int_str 203（基线 219）、dict_get_set 367（449）、gc_pause 121（140）、throw_propagate 76（81）、list_append_pop 1389（1409）、binop_int 8（10）、cmp_jump 24（25）、class_instantiate 644（1022 基线区间内）、char_at 195（204 基线区间内）、set_member 706（673，+5% 噪声区间内）、type_call 183（178，+3% 区间内）——全部持平或更优。

## 6. 过程注记

- 开发方 11-20 在途并行改动（stdio.cc/vm.cc/vm.h/intrinsics.cc，StdoutWriteState lifecycle audit）中间态编译不过，本轮全量验证改由临时 worktree（HEAD 纯净检出 + pcre2-src 拷贝）承载；16:11 本机二进制经 mtime 比对为干净 HEAD 构建，全部探针结果有效。
- 审计方三次踩中 #302 的安全标志错位 fail-open（探针/复核命令把标志写在脚本路径后被静默丢弃），该缺陷的实际危害比登记时预估更高。
- 套件断点续跑的陈旧判定（Linux 主机 tests/.run_state 残留）产过假绿，聚焦甄别一律 `--fresh`。
- 守卫编辑纪律新增教训：指纹类守卫（canary）的任何脚本行变更都会移动指纹，编辑必须用零新字面量构造（chr(13)/chr(47)）。

## 7. 遗留与顺延（如实记录）

- **Linux 主机 TSan 验证项顺延（#187 判据）**：本轮 Linux 主机验证项交付了构建验证 + 聚焦套件 + #305/#264 两个新问题；#187 的 TSan 翻转协议需在 Linux 主机新建 TSan 构建态（scratch worktree + 全量构建 + tsan3/tsan4 churn 守卫矩阵），其权威判据本就依赖下游 ut_model_tree 会话，顺延至下一轮与下游会话合并执行。
- **Linux 主机 ASan 验证项顺延**：同因（Linux 主机单构建态约束），本轮 Linux 主机以 release 聚焦套件承载。
- **#292 收敛专项未推进**：本轮双测量（ASan full-forensics 64/72 + mem_suite 27/29）确认窗口回归（≤11-16）在 HEAD 持续、release 环境健康（full-forensics 75/75），维持 open 移交收敛专项，未新测。
- **#134/#133 Windows 主机 flake 家族**：conpty repaint/popen console mode 在聚焦轮间歇红，按既有记录处理，未深挖。
- **#302 的 Windows 平台验证未做**：GetOptionsWin 对错位安全标志的行为（静默丢弃还是报错）待 Windows 主机专项；POSIX 侧 fail-open 已实锤登记。
