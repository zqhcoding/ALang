# Issue #409: [vm·中] str/bytes 方法家族（for-in O(n²)/find 负 start/eval env NUL 改写用户容器/.length 二次错误/建议表死名）

- **分类**: VM 字符串与 bytes
- **风险**: 中（大字符串遍历分钟级；静默错值；用户数据被改写）
- **日期**: 2026-11-30
- **状态**: tofix（2026-11-30，读码发现；P2 批次）

## 家族清单

1. for-in 字符串（与 `iter(s)`）每轮 `CodepointToByteIndex` 从字节 0 重扫：O(n²)——20 万字符约 4 分钟（`s[i]` 下标已有 anchor 缓存，此路径没有）。
2. `find(sub, start)` 负 start 被钳到 len：`"abcabc".find("a", -3)` 得 -1（其余索引形式均支持负数回绕）。
3. eval 的 env 同步 `InternDeep` 把容器内每个字符串换 interned 副本且按 c_str 截断：`eval("1", {"lst": ["a\0b"]})` 后 env 内字符串被改写为 "a"——用户数据被静默改写；同函数使 NUL 前缀键合并。
4. `.length()` 错误指引"use '.length' without parentheses"，但 `.length` 属性访问又报 "expected object slot"（二次错误）；建议表含死名（rFind/rStrip/startswith/endswith）且漏 byteLen。

## 修复方向

for-in 复用 anchor 缓存或预计算码位偏移表；find 负 start 回绕（对齐其它索引）；env 同步不做 intern 改写（保真引用）；错误指引闭环 + 方法表清理。守卫：大字符串遍历时延上限、find 负 start、eval env NUL 保真、`.length` 指引链。
