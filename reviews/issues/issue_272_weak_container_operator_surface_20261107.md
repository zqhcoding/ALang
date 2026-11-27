#272 — [gc/弱引用·中] 弱容器算子支持缺失：下标读写与 WeakSet 直接 for-in 被 TypeError 拒绝（SPEC §15.5 明文承诺与普通 dict/set 一致）

- **分类**: 运行时（GC 弱引用三形态之弱容器 × 算子分派），属 SPEC 与实现之间的差距
- **风险**: 中。SPEC 章节自带示例（`d["cache"] = big`）直接失败；方法桥（put/get/has/add/len/iter）已接线，算子路径漏接，导致同一个容器有两种访问方式而只有一半可用
- **日期**: 2026-11-07（审计方两周提交审计发现，`b2127b7c` 弱容器批次引入）
- **状态**: resolved（2026-11-11 审计方验收通过）。`57f32af7` 实现下标读写走方法桥，并产出 WeakSet for-in 升级；守卫转绿。代码审阅确认 Upgrade→MakeObject→GcUnref 所有权链与既有弱 dict 路径一致，聚焦回归与 release benchmark 复验全部通过，见 tofix_issue_272_resolved.md

## 观测行为（实测，macOS arm64 release）

| 形态 | 期望（SPEC §15.5） | 实测 |
|---|---|---|
| `WeakValueDict()` + `d["cache"] = big`（SPEC 示例原文） | 下标写可存储 | `TypeError: expected integer index for subscript, got: str` |
| `WeakKeyDict.put(k,v)` 后 `kd[k]` | 下标读可解析 | `TypeError: expected integer index for subscript, got: object` |
| `WeakSet` + `for x : s` | for-in 直接遍历存活成员 | `TypeError: for-in requires a list, string, bytes, dict, or iterator, got: object` |
| `put/get/has/len/iter` 方法接口 | 可用 | 全部正常（含 `iter(WeakSet)`） |
| `for e : WeakKeyDict` | — | 正常（dict 族 for-in 可用，set 形态缺） |

注：`iter(WeakSet)` 可用，但直接 `for x : s` 不可用。for-in 的可迭代类型分派
未把弱 set 对象纳入（同为 object 位型的弱 dict 却可用，说明 dict 族走了
className 识别，而 set 的分派漏配了这一类型）。

## 源码证据

- `lang/c/vm/core/builtin/weak_container.cc`：仅桥接方法调用（put/insert/get/has/contains/add…，经 `call.cc` 分派）；
- 下标读写路径（`InstLoadSubscript`/`InstStoreSubscript`）与 for-in 可迭代分派未接入弱容器类型；
- SPEC 引用：`SPEC_zh.md` §15.5「读写作与普通 dict/set 一致」，示例 `d["cache"] = big`（`81efee79` 新增章节）。

## 复现测试用例

- `tests/gc/test_gc_weak_container_operators.al`（RED：下标写、下标读、WeakSet for-in 三条断言当前失败；put/get/len/iter 的正向断言同文件钉为绿色）

```
output/bin/al tests/gc/test_gc_weak_container_operators.al   # 修复前 rc=1（首个 TypeError 即失败）
```

## 处置方向

下标读写与 for-in 分派共三处接入弱容器桥：下标写走 put 语义，下标读走 get
语义，WeakSet 纳入 for-in 可迭代分派。守卫三断言转绿即完成。
