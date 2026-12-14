# 阶段 7B 审计报告：内置函数（§18.6）+ 内置原生模块 + 业界对标设计评审

- **日期**: 2026-09-23（macOS arm64，Apple M4，release）
- **基线**: HEAD `1aee98ef`（7A 收尾后）
- **范围**: §18.6 内置函数七分类（~69 intrinsics）+ 15 个内置模块（~296 注册 API）+ stdlib logging.al；功能/错误路径探针 + F2 设计评审

---

## 1. 阶段总结

| 项 | 数量 |
|---|---|
| 新增测试 | 4（fs 错误族 G、socket/http 错误族 G、json 诊断 R、builtin 3 文件：转换路径 G + eval R + 宽松解析钉） |
| 缺陷单 | 3 张实现缺陷（#84 中 / #85 低 / #90 高）+ 4 张规格修订提案（#86/#87/#88/#89 低-低-中） |
| 设计评审 | 8 维度横向矩阵 + 逐模块对标（§3），判定：更优 4 / 持平 9 / 更差 4 |
| 探针覆盖 | fs 9 态 / json 13 态 / socket+http 6 态 / re 4 态 / time 4 态 / os/sys 5 态 / math 5 态 / 内置函数 20+ 态 / http+array API 静态盘点 |

**合规要点**：fs 全错误族类型化（FileNotFoundError.path / IsADirectoryError / ValueError 带 mode 回显）。socket/http 类型化错误族（ConnectionRefusedError/DnsError/OSError）。re RegexError 带位置，\w ASCII-only（#42 定论维持）。time.monotonic 三精度齐备，sleep 负值抛 ValueError。math DomainError/OverflowError 类型化。getEnv 返回 void（#45 定论维持）。min/max/sum/sorted/iter/next 错误类型全部与 §18.6/§27 一致。NaN/Infinity JSON 严格拒绝。转换错误消息带原值。

---

## 2. 缺陷清单

| # | 风险 | 类型 | 标题 | 守卫 |
|---|---|---|---|---|
| 84 | 中 | 实现缺陷 | eval() 编译失败静默返回 void（SPEC 明文「致命编译诊断不可捕获」；静默形态比声明的两种行为都差） | tests/builtin/test_eval_syntax_error_silent.al（RED） |
| 90 | 高 | 安全默认 | HTTPS 证书校验默认关闭且无开启途径：libhv 全后端默认 VERIFY_NONE，ALang 零设置零选项，https 请求可被 MITM（Man-in-the-Middle，中间人攻击）；业界全部默认校验 + 显式 opt-out | 修复后补充测试（自签证书必须失败） |
| 85 | 低 | 实现缺陷族 | json 三个问题：JSONDecodeError 无位置、尾随内容宽松接受、stringify(module)→{} stringify(fn)→null | tests/json/test_diag_fidelity.al（RED） |
| 86 | 低 | 规格修订 | str→int atoi 族宽松解析 + 隐式八进制（`"12abc"`→12、`"0o17"`→0、`"0755"`→493），Python/Go 均严格解析 | tests/builtin/test_str_to_int_lenient_parse.al（钉） |
| 87 | 低-中 | 规格修订 | json 整数 1e15 阈值 → int64 保真缺口（雪花 ID/微秒时间戳 round-trip 失真；Python 任意精度、Go 有 json.Number 路径，ALang 无无损路径） | 随修复补充测试 |
| 88 | 低 | 规格修订 | `open` 在 §18.6 内建表却需 import fs，内建契约自洽性矛盾（Python 真内建 / Go 无别名，ALang 两头都不符合） | 探针记录 |

---

## 3. F2 设计评审

### 3.1 横向维度矩阵（8 项）

| 维度 | 判定 | 依据 |
|---|---|---|
| ① 错误模型统一性 | **更优** | 全部 15 模块 + 内建函数抛 §27 类型化异常（本轮 40+ 错误路径探针零返回码混合）；对照 C/Go 的错误值混合、Lua 的 nil+msg，类型化异常是 scripting 语言最佳实践且 ALang 执行得比 Python 更彻底（错误全部带 .message/.filename/.lineno extAttr 家族） |
| ② 命名一致性 | 持平 | camelCase 强制执行到位（AGENTS.md 规则实测无违例，单词形式 loads/scandir 合规）。瑕疵：json parse/loads + stringify/dumps 双套别名冗余（业界各只有一套）；`not` 关键字 vs `and`/`or` 缺失不对称（#83） |
| ③ 参数风格 | 持平偏优 | kwargs 一等公民（mkDir(path,recursive,existOk)、json.stringify(indent,sortKeys)、socket 超时参数），达到 Python 水准，优于 Go 无 kwargs |
| ④ str/bytes 与编码默认 | 持平 | bytes(str) 严格 UTF-8 编码、popen 严格解码带 .position、str(bytes) U+FFFD 替换规则 SPEC 明文，文档化程度好 |
| ⑤ 资源生命周期与超时 | 持平 | 连接类函数全部显式 timeoutMs 参数，优于 Go http.Client 那个无默认超时、常被批评的设计；但无默认超时保护（调用者必须记得传）；#61/#63 家族已收尾；socket 句柄注册表关停扫除 |
| ⑥ 安全默认 | **更差** | #90：https 证书校验默认关闭且 API 无开启途径（业界全部默认校验 + 显式 opt-out），TLS 加密无身份验证，MITM 可行。路径/缓存层穿越防护已有 |
| ⑦ 协程/异步集成 | **更优** | 双模式 I/O（§13.7）：同一函数在主协程协作阻塞、在 co 中自动让出，Node 的 sync/async 双 API 体系和 Python 的同步/asyncio 双函数体系在 ALang 中不存在；本轮 http/socket 错误路径在协程上下文行为一致 |
| ⑧ 错误消息与位置 | 持平 | fs/re/time/net 消息具体（带 path/mode/position）；json 缺位置（#85）；math 域策略不一致（sqrt(-1)→DomainError 而 log(0)→-Inf 静默，Python 一律 ValueError） |

### 3.2 逐模块对标

| 模块 | 对标 | 判定 | 关键证据 |
|---|---|---|---|
| fs（40 API） | Python os+pathlib / Node fs | 持平 | 错误族全类型化带 .path；kwargs mkDir；函数式路径（同 Go filepath，无 pathlib 对象模型，取舍一致）；读目录 listDir/scandir 双名冗余 |
| http（12 API：7 动词 + server/stream） | undici fetch / Go net/http / httpx | **持平偏优**（安全项除外） | 双模式让出（两者皆无）；7 动词全 REST 覆盖 + headers/chunkCb 流式响应/双超时 kwargs；#90 TLS 校验缺口；URL scheme 无前置校验（`http.get("notaurl")`→DnsError 而非 InvalidURL 类）；无默认超时 |
| socket（14 API） | Python socket / Go net | 持平 | typed 异常族齐；超时显式；bind 错误消息无 errno 细节（Python 有 winerror/errno） |
| time（12 API） | Go time / Python time | **持平偏优** | monotonic/monotonicMs/monotonicNs 单调钟三精度齐备（业界最佳实践）；now→dict{sec,nsec}；sleep 负值 ValueError |
| re（24 API） | Python re / Go regexp / Rust regex | 持平 | RegexError 带位置（优于 Python 的 re.error 位置信息形态）；`\w` ASCII-only 为 #42 定论取舍，国际文本支持弱于 Python（Unicode 默认）与 Rust regex，SPEC 已如实记载，保持 |
| json（8 API） | Python json / Go encoding-json | 持平 | NaN/Infinity 严格拒绝（与 Python 一致）；缺口：#85 三项诊断 + #87 int64 阈值；双套命名冗余 |
| os/sys（25 API） | Python os+sys / Node os+process | 持平 | getEnv void 定论、argv[0]=脚本绝对路径定论、pid/uid/gid/uname/chdir 全齐；错误类型化（chdir→FileNotFoundError） |
| math（54 API） | Python math / Go math | 持平 | DomainError/OverflowError 类型化（优于 C 的 EDOM 静默）；不一致点：log(0)→-Inf 静默 vs sqrt(-1)→DomainError，域策略应统一（随下次 math 触碰定论） |
| 内置函数（69） | Python builtins / JS globals / Go predeclared | 持平 | 转换错误 ValueError/TypeError 消息带原值（Python parity）；#84 eval / #86 int 宽松 / #88 open 归属；print/println 双函数（业界罕见但无害）；input() 自动类型推断为 ALang 独有魔法（隐式转换坑，已知取舍，建议 SPEC 警示已足）；range 物化非惰性（与 2/3 参语义一致、内存行为由阶段 8 fuzz 覆盖） |
| logging.al | Python logging | 持平 | 层级/handler/formatter 齐备（阶段 1 #5 修复后）；单文件 stdlib 源码模块是 stdlib 形态的好样板 |
| debug/pty/signal/common | 各业界等价物 | 持平 | 覆盖面小而专；本轮无缺陷发现 |
| array（12 API） | **numpy**（ndarray 栈） | 持平 | 勘误：array 非「容器函数库」而是 numpy 式数值计算栈（ndarray/zeros/ones/eye/arange/linspace/diag/full/identity/likes/fromBytes），与内建 tensor 类型 + graph 共同构成数值计算层，是 ALang 差异化方向，暂缺广播/ufunc 生态属早期形态合理 |

### 3.3 「更差」项汇总（含 7A 遗留，全部已立单）

1. **#90（高）HTTPS 证书校验默认关闭且无开启途径**：业界全部默认校验 + 显式 opt-out；本设计评审最重要发现。
2. **#89 跨 dlopen 边界 C++ 异常错误通道**（7A §5.3-1，LangModuleApi）：业界为返回码+pending error；建议 status 形态 + 工具链约束文档化。
3. **#86 int() 宽松解析**：业界严格解析。
4. **#87 json int64 保真**：业界（Python）任意精度 / Go 无损路径。

### 3.4 「更优」项汇总（保持并宣传）

调用末扫除、指针身份防御、扁平 LangSlot 值传递、双模式 I/O、§27 全家族类型化错误 + extAttr（.path/.code/.position）体系、显式超时参数文化、单调钟三精度。

---

## 4. 测试用例集合

- tests/builtin/：`test_conversion_error_paths.al`（G）、`test_eval_syntax_error_silent.al`（R）、`test_str_to_int_lenient_parse.al`（钉）
- tests/fs/：`test_error_types.al`（G）
- tests/json/：`test_diag_fidelity.al`（R）
- tests/socket/：`test_error_types.al`（G）

---

## 5. 结论

7B 审计完成：2 实现缺陷 + 3 规格修订提案 + 1 张 7A 遗留设计单（跨边界异常通道，#89）已立单入库；设计评审矩阵显示 ALang 内置能力整体达到业界水准，错误模型与协程集成为显著优势，主要缺口集中在 json 保真/诊断与若干内建函数语义宽松点。

**验收后记（2026-09-27）**：#84–#88、#90 全部修复/定论完成（#90 TLS 默认校验经运行时三态实测并以永久守卫固定），守卫全数转正，双轮 1012/1012 全绿；#89 阶段 1（工具链约束文档化）完成，status 形态与 ABI 冻结保持 open 跟踪。文件层以 `tofix_issue_N_resolved.md` 完成（详见 `reviews/issues/summary.md` 阶段 7 验收节）。

**遗留跟踪**：Linux/Windows 补验清单（stage7a_report.md §7 + 本轮 json/socket/TLS 测试随套件执行）待远程环境；#89 中长期演进项。
