# Issue #403: [vm·中] 容器方法语义家族（filter 真值分裂/join NUL/sort 比较器静默忽略/-0.0 哈希违约/同名类键合并/slice 非整静默/sum 跳过）

- **分类**: VM 内置类型方法（语义一致性）
- **风险**: 中（静默错误结果；哈希/等值契约破坏使集合行为随表状态翻转）
- **日期**: 2026-11-30
- **状态**: resolved（2027-01-02 审计方验收通过）
- **原状态记录**: tofix（2026-12-30 开发方补齐阻塞项，待审计方验收；此前：2026-12-30 审计方验收不通过）。更早记录：tofix（2026-11-30，读码发现；P2 批次）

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

## 修复记录（2026-12-04）

状态：tofix，等待审计方验收。七形态复核：六处修复、一处复核为无缺陷，代码提交见本节末尾。

1. filter 真值分裂：list/dict/set 三处 filter 谓词判定改为 IsTruthy（与 if 同一张真值表），`[1,2,3,4].filter(x => x % 2)` 得 `[1, 3]`。
2. join NUL：三处 join 分隔符改为长度感知构造（data/size 取代 c_str），元素侧本就长度感知，往返对称；守卫以 chr(0) 作分隔符断言码点数。
3. sort/min/max 参数：sort/min/max 收到任何参数即抛 TypeError（SPEC 记载的是无参固定排名形式，比较器从未受支持）。
4. -0.0 哈希：SlotHash 对 double 先归一 ±0（值等则哈希等），set contains/remove、dict 单键行为确定，不再随探测链翻转。
5. 同名类 type 键：复核为无缺陷——== 对 TypeType 按名字符串内容比较（COMPARE_OP 宏 strcmp 路径），SlotHash/SlotEqual 同为内容哈希等值，dict 合并与 == 一致（审计单描述的"== 按指针不等"与现行代码不符，不同模块同名类跨域合并是有名合并语义的一致结果）。
6. slice/replace：list.slice 的 start/end/step 存在即必须为 int（end 仍接受 void 表示缺省），否则 TypeError；str.replace 定参为两个字符串参数，多余参数 TypeError（SPEC 只记载双参形式）。
7. list.sum：非 int/float 元素抛 TypeError（与全局 sum() 的元素契约一致），int 精确累加路径不变。

验证：守卫 `tests/list/test_container_method_semantics.al` 七形态全绿；聚焦回归 list+dict+set+string+basic+SPEC 93/93 ×2 全绿。
