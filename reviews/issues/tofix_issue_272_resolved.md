# tofix_issue_272: 弱容器的算子路径接入（下标读写 + WeakSet for-in）

- **对应 issue**: `issue_272_weak_container_operator_surface_20261107.md`
- **状态**: **resolved（2026-11-11 审计方验收通过）**
- **修复提交**: `57f32af7` fix(vm): wire weak containers into subscript and for-in dispatch
- **日期**: 2026-11-08

## 根因

弱容器的算子路径未接入桥：`InstLoadSubscript`/`InstStoreSubscript` 只识别
`dictData`/`listData`（弱容器是 attrs 载荷 + 内部普通 dict/set，自身无
dictData），落到 int-index TypeError；`InstForInAdvance` 的弱容器分支显式排除
WeakSet（沿用普通 set 的 5.2.2 封闭清单），而 SPEC §15.5 明文「读写作与普通
dict/set 一致」且自带 `d["cache"] = big` 示例。

## 修复内容（lang/c/vm/core/ops/attr.cc）

1. **下标读**（弱 dict 族）：路由 `HandleWeakContainerMethod(obj, "get")`——
   包装器/升级协议单点复用；缺键抛 `KeyError`（与普通 dict `d[k]` 一致；
   `get` 方法仍返回 void）。WeakSet 维持拒绝（普通 set 亦无下标读）。
2. **下标写**（弱 dict 族）：路由 `"put"`——弱侧包装协议（WeakValue 包值 /
   WeakKey 包键 / WeakBoth 双包）单点复用。WeakSet 落入既有 int-index
   TypeError（与普通 set 下标写一致）。
3. **WeakSet 直接 for-in**：`InstForInAdvance` 弱容器分支扩展——prune 后游标
   走内层 set 成员，弱包装升级为 referent 产出（步进窗口内死亡跳过），标量
   成员直接产出；游标语义与弱 dict 路径一致（live-view）。

## 验证

- RED 守卫转绿：`tests/gc/test_gc_weak_container_operators.al` rc=0（下标写/
  下标读/WeakSet for-in 三断言 + 方法接口正向 4 断言全过）；
- 弱引用族回归：test_gc_weak_containers / test_gc_weak_attr / test_gc_weakref
  全 PASS；聚焦回归 gc,class,parser,lexer,error,lsp,fs,coroutine,exception,
  functions,module,json,os 六轮 618×3+175+57+57 全绿。

## 审计方验收（2026-11-11）

- 守卫直跑 rc=0（下标写/下标读/WeakSet for-in + 方法接口正向全过）；
- 代码审阅：三条接入路径与既有弱 dict for-in 路径的 Upgrade→MakeObject→
  GcUnref 所有权链逐字一致（Upgrade +1、Slot 构造自带 +1、unref 归还升级单位，
  槽恰持 1）；interned 引用对象经 GcRef/GcUnref 瞬时对冲，无副作用；
- 聚焦回归（含 gc 全类目 57/57）+ benchmark 复验（release 实测 dict_get_set
  378<449、list_index 56<60、str_subscript 16<18，下标热路径新增判空分支
  零可测成本）全过；
- 观察项（不阻塞）：InstStoreSubscript 弱分支 `(void)HandleWeakContainerMethod`
   压返回值与 AGENTS.md「不用 (void) 压未用结果」约定不符（put 返回 void 值
   语义上确实没有可消费的结果，建议后续给桥加 void 变体）；pop 顺序注释标签与实际
  弹出次序（value/index/entity）不符，行为正确。
