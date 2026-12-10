# Issue #410: [path·中] path 模块家族（relative 空串/format 接受容器/非整静默/尾反斜杠/commonPath 歧义/Windows 编码/NUL）

- **分类**: path 模块
- **风险**: 中（边界输入静默错值；Windows 非 ASCII 路径全函数失败）
- **日期**: 2026-11-30
- **状态**: resolved（2026-12-10，path 守卫通过，Windows 宽路径证据除外）。

## 家族清单

1. `relative` 直用 `lexically_relative`：混合绝对/相对、跨根、`..` 负计数返回空 path——SPEC 承诺跨根"返回 to 本身"（lexically_proximate 语义）。
2. `format` 只查 OBJECT：list/set 通过后四字段全 VOID → 返回 ""（SPEC：TypeError）。
3. `baseName` 非 int/str 的 ext 静默忽略；多数函数仅查下界 argc（多余位置参数静默；SPEC：TypeError）。
4. normalize/resolve 弹尾部 `\`（POSIX 上反斜杠是文件名字符，SPEC toSlash 条款自相矛盾）；`resolve` 的 getcwd 失败静默返回相对路径。
5. `commonPath`：`/` 前缀返回 ""（SPEC：返回作为前缀的路径）；混用绝对/相对被当作公共。
6. Windows 无宽路径守卫：全部函数用窄 char* 构造 fs::path，GBK locale 下非 ASCII 抛 system_error（fs 模块已守卫，path 未对齐）。
7. 全函数 NUL 截断（`join("a\0b","c")` 得 "a/c"）。

## 修复方向

relative 补 proximate 语义；format/类型/argc 严格化；POSIX 尾反斜杠保留 + getcwd 失败抛错；commonPath 根处理；Windows 宽路径 + try/catch 对齐 fs；NUL 拒绝。守卫：七形态。

## 修复记录（2026-12-04）

状态：tofix，等待审计方验收。八形态复核：六处修复、一处部分修复（item 6 Windows 宽路径待实机）、一处随 ABI 整备闭合（item 7 NUL），代码提交见本节末尾。

### item 7 修复记录（2026-12-07）

NUL 拒绝随 `lang_module.h` 长度感知 ABI 整备闭合：新增 `PathArgsHaveNul` 入口
拒绝——全部 15 个路径函数对携带内嵌 U+0000 的字符串参数抛 `ValueError`（消息含
"path must not contain NUL bytes"，与 fs/os 模块的既有拒绝同形）；`format` 的
base/dir/name/ext 四字段经长度感知读取（`GetFormatField` 改 strLen 权威提取，
原 strlen 赋值会先截断后检查）后同检。守卫
`tests/path/test_path_nul_reject.al`（15 入口 + format + 无 NUL 输入行为不变，
18 断言）全绿；SPEC path 章节新增 NUL 拒绝段（zh/en）。

1. relative：lexically_relative 结果为空（跨根、混合绝对/相对、`..` 逃逸）时回退 to 本身（规范 proximate 语义）。
2. format：仅接受 dict（GetContainerKind 检查），list/set 抛 TypeError，不再四字段全 VOID 返回空串。
3. 类型/argc 严格化：relative/format/baseName 补上界与参数类型校验（多余位置参数 TypeError、非字符串 ext TypeError）；dirname/extname 等在注册层已有定参守卫。
4. normalize/resolve：POSIX 上尾部反斜杠是文件名字符——只剥 `/`（Windows 分支保留原剥 `\` 行为）；resolve 的 getcwd 失败抛 RuntimeError，不再静默返回相对路径。
5. commonPath：混合绝对/相对返回 ""（原被当作公共段）；仅共享根的绝对路径返回 ""（对齐规范示例 `/a/b` vs `/c/d`）；某输入恰为根时根作为前缀返回 `/`。
6. Windows 宽路径守卫：部分修复——本机为 POSIX 无法实测 GBK locale 行为，构造路径的 system_error 处理随 Windows 实机验证批次确认。
7. NUL 截断：输入在模块边界前已按 C 串截断（长度感知 MakeString 属 vendored ABI 功能变更，同 #405/#408 缺口），延后。

验证：守卫 `tests/path/test_path_edge_semantics.al` 六形态全绿；聚焦回归 path+basic+SPEC 全绿。
