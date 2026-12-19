# Issue #536: [array·中低] 二级转置返回活源对象：快照持有反向引用

- 类别：array 语义
- 风险：中低（转置语义丢失：`t2 == m` 为 true，经 t2 读到 m 的当前值；与 #411 修复记录"转置是独立克隆、无互指"矛盾）
- 日期：2026-12-19
- 状态：open（审计方新立；#411-8 残留）

## 现象（实测，macOS arm64 release）

```al
import array
m = array.ndarray([[1.0, 2.0], [3.0, 4.0]])
t = m.T            # 一级转置是独立快照（t != m ✓）
t.set(0, 1, 77.0)
t2 = t.T
t2 == m            # true —— 二级转置返回活源对象本身
t2.toList()        # [[99,2],[3,4]]（m 的当前值），应为 transpose(t)=[[1,2],[77,4]]
```

一级 .T 的双向隔离成立；快照对象的 .T 返回对源的活引用。

## 复现测试用例

`tests/array/test_array_transpose_snapshot_chain.al`（守卫已写入仓库，当前 RED：`second transpose returned the live source object`）。

## SPEC 引用

§8（array：.T 快照语义）。

## 源码证据

`modules/array/array_adapter.cc` 转置实现：快照对象缓存了源引用，二次转置直接返回源引用而非再克隆。

## 修复方向

转置一律返回新快照；快照对象的 .T 按自身数据再转置（不命中"源即转置"短路）。
