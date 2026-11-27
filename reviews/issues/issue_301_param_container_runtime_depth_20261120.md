# Issue #301: [vm/语义·中] 参数注解的运行时校验只做容器形态不做元素类型：`list[int]` 形参收 `["a"]` 放行，与 SPEC §3.3.4「对每个实参校验注解」承诺不符

- **分类**: VM / 参数注解运行时约束（特性 9680f5d01 本身）
- **风险**: **中**。SPEC §3.3.4 明文「运行时校验：调用进入被调函数时对**每个实参**
  校验注解」；实现（`lang/c/vm/core/ops/call.cc` 4060–4086 一带）对 `list/set/dict`
  参数只校验容器形态（`listData/setData/dictData` 非空），不校验元素类型：
  `func G(xs : list[int])` 收到 `["a"]` 会静默放行。标量（int/float/bool/str）与
  PascalCase 类名（MRO）的运行时校验实测完好。
- **日期**: 2026-11-20（审计轮的参数注解探针发现）
- **状态**: resolved（2026-11-24 开发方验收）。守卫用例直接运行 rc=0（container-elem
  / dict-elem / set-elem 拒绝、dict-ok、类链 direct/subclass-ok sibling-deny
  全部正确）；聚焦套件 type_annot,cli,safety 在三种模式下 53/53 全部通过（macOS ASan
  树 `c2e773b7`）。修复内容：
  两个层面：
  1. **元素级运行时校验**（SPEC §3.3.4 承诺）：Code 增加并行的 `argAnnotations`
     （编译期 ResolveTypeAnnotation 全量解析，缓存载荷头序列化往返，
     kCompilerSemanticsVersion 随载荷变更升到 3）；运行时 callee 入口对
     `list/set` 逐成员、`dict` 按键和值递归校验元素注解，类元素走 MRO，
     `*` 通配与裸容器不校验；int 压缩表示的 list 按 int 内容判定；
     元素不匹配消息 `parameter '<名>' expects '<注解>', got element '<类型>'`。
  2. **连带修复（同条款既有缺陷）**：类名注解的 MRO 匹配此前从未真正爬过
     基类链：walk 用了方法码的 parentClassCodeIndex，实例链应该用类码的
     baseClassCodeIndexes。子类实参被父类注解拒绝，违反 §3.3.4「父类
     链可满足」。现改为沿 baseClassCodeIndexes 做有界 BFS，覆盖多重继承。
   SPEC §3.3.4 第 3 条补上元素校验的表述；审计方守卫的期望翻转，覆盖面扩大（dict/set/
   通配/裸容器/类链三态）。type_annot 36/36 + class/functions/jit
   187/187 全部通过。

## 观测行为（实测，HEAD `4f6573c71`，macOS arm64 release）

```al
func G(xs : list[int]) { return xs.len }
<: G([1, 2, 3])   # 3，正确
<: G(["a"])       # 1 —— 期望 TypeError（元素 "a" 非 int），实际放行
```

对照组（全部正确）：

| 形态 | 实测 |
|---|---|
| `func Fd(x : float)` 收 `int` | TypeError（无数值提升）✓ |
| `func H(b : bool)` 收 `int` | TypeError ✓ |
| `func Fs(s : str)` 收 `int` | TypeError ✓ |
| `func Speak(pet : Dog)` 收父类 `Animal` | TypeError（MRO 严格）✓ |
| `func G(xs : list[int])` 收 `["a"]` | **放行（即本缺陷）** |

## 根因方向

`call.cc` 的运行时参数校验 switch 对 `ConstType_list/set/dict` 只做
`IsObject() && listData != nullptr` 形态断言；注解里的参数化元素类型信息
（`list[int]` 的 `int`）没有进入运行时校验路径。编译期校验（#25 递归
嵌套合法性）与运行时校验的口径不一致：编译期拒绝非法的注解名，
运行时只查基础形态。

## 定案建议（spec-first 二选一）

1. **实现补齐**：元素级运行时校验（逐元素比对 ConstType，class 参数化
   元素做 MRO）。成本：每次调用多一次 O(n) 元素扫描，热路径影响需评估；
2. **SPEC 收口**：§3.3.4 明文「容器参数仅校验容器形态，元素类型仅编译期
   字面量可推断时校验」——与 #25 的编译期范围一致，运行时保持形态级。

倾向方案 2（与既有编译期口径对齐、零运行时成本），但需所有者定案。

## 复现测试用例

`tests/type_annot/test_param_container_runtime_depth.al`（审计方已登记入库，RED
状态，现状期望值随定案方向而定）。

## SPEC 引用

SPEC_zh §3.3.4（参数注解的三条真实约束）；§20（执行治理）。

## 源码证据

`lang/c/vm/core/ops/call.cc` 运行时参数校验 switch（ConstType_list 分支
仅形态断言）；`lang/c/compiler/expr_containers.cc:352`（编译期对字面量
实参做元素级校验，证明元素信息在编译期可得）。
