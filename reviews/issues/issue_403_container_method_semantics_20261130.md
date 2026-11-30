# Issue #403: [vm·中] 容器方法语义家族（filter 真值分裂/join NUL/sort 比较器静默忽略/-0.0 哈希违约/同名类键合并/slice 非整静默/sum 跳过）

- **分类**: VM 内置类型方法（语义一致性）
- **风险**: 中（静默错误结果；哈希/等值契约破坏使集合行为随表状态翻转）
- **日期**: 2026-11-30
- **状态**: tofix（2026-11-30，读码发现；P2 批次）

## 家族清单

1. `list/dict/set.filter` 只认严格 `SlotBool true`，而 `if` 用全真值表：`[1,2,3,4].filter(function(x){ return x % 2 })` 得 `[]`。
2. `list/dict/set.join` 分隔符经 c_str 构造：NUL 截断（元素侧 NUL 保真，不对称）。
3. `sort`/`max`/`min` 对传入参数不做任何检查：比较器/key 静默忽略，按默认排序返回——调用者以为自定义排序生效。
4. `SlotHash` 对 double 按位哈希而 `SlotEqual` 值相等：`-0.0` 与 `0.0` 相等但哈希不同 → dict 双键、set contains 失败、remove 失手，行为随探测链翻转（libstdc++ 位哈希；libc++ 特判归零，跨平台行为不同）。
5. `type(P1)` 与 `type(P2)`（不同模块同名类）哈希/等值按名字符串：dict 以 type 为键时两类型合并为一个键（`==` 却按指针不等）。
6. `slice()`/下标切片对非整数边界/步长静默当缺省（`a.slice("1","4")` 全量拷贝）；`replace(old,new,count)` 第三参不校验（测试已传 count 却被忽略）。
7. `list.sum` 静默跳过非 int/float 元素（str/bool 不报错不计入）。

## 修复方向

filter 改用 if 同款真值表；join 分隔符长度感知；sort/max/min 对参数抛 TypeError；double 哈希归一 ±0；type 键改对象身份（或文档化按名合并并让 `==` 一致）；slice/replace 非整 TypeError；sum 对非数值 TypeError（或 SPEC 明文跳过）。守卫：七形态各一。
