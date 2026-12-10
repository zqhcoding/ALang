# Issue #409: [vm·中] str/bytes 方法家族（for-in O(n²)/find 负 start/eval env NUL 改写用户容器/.length 二次错误/建议表死名）

- **分类**: VM 字符串与 bytes
- **风险**: 中（大字符串遍历分钟级；静默错值；用户数据被改写）
- **日期**: 2026-11-30
- **状态**: resolved（2026-12-10，字符串与 bytes 守卫通过）。

## 家族清单

1. for-in 字符串（与 `iter(s)`）每轮 `CodepointToByteIndex` 从字节 0 重扫：O(n²)——20 万字符约 4 分钟（`s[i]` 下标已有 anchor 缓存，此路径没有）。
2. `find(sub, start)` 负 start 被钳到 len：`"abcabc".find("a", -3)` 得 -1（其余索引形式均支持负数回绕）。
3. eval 的 env 同步 `InternDeep` 把容器内每个字符串换 interned 副本且按 c_str 截断：`eval("1", {"lst": ["a\0b"]})` 后 env 内字符串被改写为 "a"——用户数据被静默改写；同函数使 NUL 前缀键合并。
4. `.length()` 错误指引"use '.length' without parentheses"，但 `.length` 属性访问又报 "expected object slot"（二次错误）；建议表含死名（rFind/rStrip/startswith/endswith）且漏 byteLen。

## 修复方向

for-in 复用 anchor 缓存或预计算码位偏移表；find 负 start 回绕（对齐其它索引）；env 同步不做 intern 改写（保真引用）；错误指引闭环 + 方法表清理。守卫：大字符串遍历时延上限、find 负 start、eval env NUL 保真、`.length` 指引链。

## 修复记录（2026-12-04）

状态：tofix，等待审计方验收。四形态复核：三处修复、一处为既有引导设计（部分补充），代码提交见本节末尾。

1. for-in O(n²)：直接 for-in 与 iter() 两条字符串推进路径接入下标路径已有的 GcString::subAnchor 顺序锚——逐码点推进时从上一位置续扫，20 万字符 for-in 从约 4 分钟降到 ~80ms；随机回退访问仍整扫。
2. find 负 start：回绕语义与其余索引形式对齐（`find("a", -3)` 从末尾第 3 个码点起查），越负钳 0。
3. eval env 同步：值按引用忠实传递，移除字符串 intern 改写与 InternDeep 重建——env 内含 NUL 字符串不再被 c_str 截断改写，NUL 前缀键不再合并（`{"a\0b"}` 保真往返）。
4. 指引链 + 建议表：`.length()` 指引改为指向真实存在的 '.len'（原指引到不存在的 '.length' 属性形成二次错误）；kStringMethods 补 byteLen。rFind/rStrip/startswith/endswith 复核为有意的引导别名（处理器抛指路错误），非死名，保留。

验证：守卫 `tests/string/test_string_surface_family.al`（20 万字符时延上限、find 负 start 回绕、eval NUL 保真、指引链）全绿；聚焦回归 string+basic+SPEC 全绿（http_timeout 单轮一次连接拒绝为服务启动竞态，单项复跑通过）。
