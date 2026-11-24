# Issue #303 — [cli/安全·中] `--capability-scan` 对动态派发调用产出空清单：与 §20.10「超集近似」声明相悖的静默欠近似通道

- **分类**: CLI / 执行安全（静态能力预扫描 × 动态派发盲区）
- **风险**: **中**——manifest 的消费契约（§20.10）是「宿主据此生成
  `--allow-*` 参数或人工审查」；对经变量中转的模块调用
  （`m = f; m.op(path)`）扫描产出 `{"capabilities":[]}`——空清单会被
  宿主读作「该脚本无需任何能力」→ 直接无门控运行，而脚本运行时
  真实执行 fs.read。扫描自称「超集近似」（语法上出现的调用即计入
  需求），但动态派发形态连「语法上出现」都无法计入——实际是欠近似，
  且无任何 undecidable 标记。
- **日期**: 2026-11-20（蓝军 capability 攻击探针轮实测）
- **状态**: **resolved（2026-11-24 红方验收）**——守卫直跑 rc=0（可见精确
  / 中转超集非空 / 普通脚本不膨胀三臂全过）+ 聚焦套件 type_annot,cli,safety
  三模式 53/53 全绿（macOS ASan 树 `c2e773b7`）。扫描
  改两遍制：先收集全部文件的 import 绑定与别名赋值（`m = f`），再映射调用；
  接收者经别名链解析到模块后，未映射的成员名把该模块全部能力词汇计入清单
  （fs→read/write、os→spawn/env/native 域、socket/http→connect/listen 等，
  别名链深度封顶）。可见形态条目保持精确；无门控导入的普通对象调用仍产出
  空清单。SPEC §20.10 补一句中转调用计入说明（承诺本身不变）。
  守卫 tests/cli/test_capability_scan_dynamic_dispatch.al 三臂全过（可见
  精确、中转超集非空、普通脚本不膨胀）。

## 观测行为（实测，HEAD `4f6573c71`，macOS arm64 release）

```bash
# 静态可见形态：正确产出
al --capability-scan scan_visible.al
# {"capabilities":[{"capability":"fs.read","source":"fs.readFile"}]}

# 动态派发形态：空清单（脚本运行时真实执行 fs.read）
al --capability-scan scan_hidden.al
# {"capabilities":[]}
```

`scan_hidden.al`：

```al
import fs as f
m = f
op = "readFile"
path = "/etc/hostname"
<: m.op(path)
```

## 根因

`lang/cli/capability_scan.cc` 的 token 扫描只识别「模块限定调用」形态
（`fs.readFile(...)`）；经局部变量/方法名变量中转的调用无法静态映射，
被静默丢弃——既不计入清单也不产出任何「存在不可判定调用」的信号。

## 定案建议（二选一）

1. **诚实标记（推荐）**：扫描遇到无法映射的调用形态（变量中转调用、
   动态属性调用、`builtin.` 逃逸通道等）时输出
   `"undecidable": N` 字段（或 `"incomplete": true`），宿主据此降级为
   人工审查；SPEC §20.10 补「静态扫描对动态派发不构成超集」条款；
2. **保守近似**：出现动态派发形态时把该模块的全部能力词汇计入清单
   （`import fs` + 动态调用 → fs.read/fs.write 全计）——超集承诺成立，
   但白名单会明显变宽。

方案 1 成本低、语义诚实；方案 2 恢复字面超集承诺但引入配置噪声。
需所有者定案。

## 复现测试用例

`tests/cli/test_capability_scan_dynamic_dispatch.al`（蓝军落盘：可见
形态清单断言 + 动态形态按定案方向断言 undecidable 标记或保守超集）。

## SPEC 引用

SPEC_zh §20.10（静态能力预扫描）、§20.11（配方表）。

## 源码证据

`lang/cli/capability_scan.cc`（模块限定调用 token 扫描；动态派发形态
无映射路径、无 undecidable 计数）。
