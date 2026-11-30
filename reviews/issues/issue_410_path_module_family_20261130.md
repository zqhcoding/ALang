# Issue #410: [path·中] path 模块家族（relative 空串/format 接受容器/非整静默/尾反斜杠/commonPath 歧义/Windows 编码/NUL）

- **分类**: path 模块
- **风险**: 中（边界输入静默错值；Windows 非 ASCII 路径全函数失败）
- **日期**: 2026-11-30
- **状态**: tofix（2026-11-30，读码发现；P2 批次）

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
