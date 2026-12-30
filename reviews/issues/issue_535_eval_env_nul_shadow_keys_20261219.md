# Issue #535: [eval·中低] eval 向调用方 env 字典写入 c_str 截断的影子键

- 类别：内置函数/eval
- 风险：中低（调用方环境被污染：NUL 前缀键坍缩成 "" 键；字典长度变化）
- 日期：2026-12-19
- 状态：resolved（2026-12-30 审计方验收通过）
- 原状态记录：tofix（2026-12-20 开发方修复完成，待审计方验收；修复记录见 reviews/issues/tofix_issue_535.md）

## 现象（实测，macOS arm64 release）

```al
nul = chr(0)
d = {}
d.put(nul + "a", 1)
d.put(nul + "ab", 2)
before = d.len          # 2
eval("2 + 3", d)
after = d.len           # 3 —— 多出 ""->2（截断键），且沙箱内两键按 "" 合并
```

#409 修复声明"NUL 前缀键不再合并"只对调用方原有条目成立；沙箱侧仍按截断名合并并把影子键写回调用方 dict。

## 复现测试用例

`tests/basic/test_eval_env_purity.al`（守卫已写入仓库，当前 RED：`eval added shadow keys to the caller env: 2 -> 3`）。

## SPEC 引用

§18.6（eval(env)：env 只读入不写出）；§9（字符串按显式长度存储、无 NUL 终止约定）。

## 源码证据

`lang/c/vm/core/eval.cc` 环境同步的 InternDeep c_str 路径（#409 修复了字符串值面，键面残留）。

## 修复方向

env 键同步改长度承载 intern（对齐值面修复）；写回面整体禁用（env 只读入）。
