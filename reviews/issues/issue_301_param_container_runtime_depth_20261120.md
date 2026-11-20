# Issue #301 — [vm/语义·中] 参数注解的运行时校验只做容器形态不做元素类型：`list[int]` 形参收 `["a"]` 放行，与 SPEC §3.3.4「对每个实参校验注解」承诺不符

- **分类**: VM / 参数注解运行时约束（9680f5d01 特性面）
- **风险**: **中**——SPEC §3.3.4 明文「运行时校验：调用进入被调函数时对**每个实参**
  校验注解」；实现（`lang/c/vm/core/ops/call.cc` 4060–4086 一带）对 `list/set/dict`
  参数只校验容器形态（`listData/setData/dictData` 非空），元素类型不校验——
  `func G(xs : list[int])` 收 `["a"]` 静默放行。标量（int/float/bool/str）与
  PascalCase 类名（MRO）的运行时校验实测完好。
- **日期**: 2026-11-20（蓝军审计轮参数注解探针）
- **状态**: open（SPEC-实现分歧，守卫落盘）

## 观测行为（实测，HEAD `4f6573c71`，macOS arm64 release）

```al
func G(xs : list[int]) { return xs.len }
<: G([1, 2, 3])   # 3，正确
<: G(["a"])       # 1 —— 期望 TypeError（元素 "a" 非 int），实际放行
```

对照面（全部正确）：

| 形态 | 实测 |
|---|---|
| `func Fd(x : float)` 收 `int` | TypeError（无数值提升）✓ |
| `func H(b : bool)` 收 `int` | TypeError ✓ |
| `func Fs(s : str)` 收 `int` | TypeError ✓ |
| `func Speak(pet : Dog)` 收父类 `Animal` | TypeError（MRO 严格）✓ |
| `func G(xs : list[int])` 收 `["a"]` | **放行（缺陷面）** |

## 根因方向

`call.cc` 的运行时参数校验 switch 对 `ConstType_list/set/dict` 只做
`IsObject() && listData != nullptr` 形态断言；注解的参数化元素类型信息
（`list[int]` 的 `int`）没有进入运行时校验路径。编译期校验（#25 递归
嵌套合法性）与运行时校验之间出现了口径分层：编译期拒绝非法**注解名**，
运行时只查基础形态。

## 定案建议（spec-first 二选一）

1. **实现补齐**：元素级运行时校验（逐元素比对 ConstType，class 参数化
   元素做 MRO）——成本：每次调用 O(n) 元素扫描，热路径影响需评估；
2. **SPEC 收口**：§3.3.4 明文「容器参数仅校验容器形态，元素类型仅编译期
   字面量可推断时校验」——与 #25 的编译期范围一致，运行时保持形态级。

倾向方案 2（与既有编译期口径对齐、零运行时成本），但需所有者定案。

## 复现测试用例

`tests/type_annot/test_param_container_runtime_depth.al`（蓝军落盘，RED/
现状钉视定案方向而定）。

## SPEC 引用

SPEC_zh §3.3.4（参数注解真实约束三条）；§20（执行治理）。

## 源码证据

`lang/c/vm/core/ops/call.cc` 运行时参数校验 switch（ConstType_list 分支
仅形态断言）；`lang/c/compiler/expr_containers.cc:352`（编译期字面量
实参的元素级校验——证明元素信息在编译期可得）。
