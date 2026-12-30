# tofix_issue_530 — 反射读取对非 weak 声明属性也无条件解包（#501 修复的过解包面）

- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-19 开发方修复，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_530_weak_attr_reflection_asymmetry_20261219.md`

## 根因

#501 把反射读取统一改为解包，但按「槽内含 weakData 即解包」实现，面过宽：
用户自建 `weakref()` 存入普通属性是完全合法的用法，点号读有 `isWeakAttr` 门控
（类声明的 weak 字段才解包），而 getattr、vars、原生 GetAttr、方法调用回退四
类读取按节点类型无条件升级——同一属性四种读取两种答案，死亡判定也随路径分叉。

## 修复

全部无门控解包点补上与点号读相同的 `WeakAttrOn(obj, attrId)` 门控（仅类声明的
weak 字段解包；用户自建 weakref 读回持有者本身）：

1. `lang/c/vm/core/intrinsics.cc` getattr 分支与 vars 快照分支（vars 以条目的
   intern id 作门控键）。
2. `lang/c/vm/module_api.cc` ApiGetAttr 的 flat 路径与 attrs 哈希路径（哈希路径
   的 intern id 本就在手，顺带消除重复 InternName）。
3. `lang/c/vm/core/ops/call.cc` 两处方法调用属性回退取 callable 的解包点——
   用户自建 weakref callable 现按持有者调用（not-callable 错误），不再静默升级
   成目标函数。`WeakAttrOn` 从 VM 私有段移到 WeakAttrUnwrap/WeakAttrWrap 所在
   的公开段（原生 API 消费者与解释器读路径共用同一门控）。
4. 点号读、flat 快路、读属性后调用的既有门控点不变（call.cc 3432/3521 本就带
   `WeakAttrFlatOn` 门控，核对无遗漏）。

## 守卫

`tests/gc/test_gc_weak_attr_reflection_parity.al`（审计方守卫，未改动）：点号、
getattr、vars、原生四路同答 + 死亡判定同路 + 持有者存活断言。

## 验证记录（macOS arm64，release 构建，2026-12-19）

- 修复前：守卫 RED（`getattr must answer like the dot read, got Payload`）。
- 修复后：守卫直跑 PASS。
- 聚焦回归：`bash tests/run.sh --only gc,native_module,debug` 除 #529 的 RED
  守卫外零失败（含 gc 六模式轮）。
- 平台维度：两台远端主机的 gc/native_module 类目复跑在修复批次 bundle 验证轮
  执行。

## 审计方验收记录（2026-12-30）

审计方守卫 `tests/gc/test_gc_weak_attr_reflection_parity.al`（未被改动）直跑通过，ASan 下通过。
