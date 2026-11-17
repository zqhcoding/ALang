# Issue #294 — [vm/ops] 类成员字符串值转 tensor 的转换缺口：Slot::Tensor(nullptr) 占位

- **分类**: 运行时（tensor 图运行时 × 类成员初始化）——功能缺口（RUN_TENSOR 构建面）
- **风险**: **低**——RUN_TENSOR 特性关闭时零影响（tensor 图运行时本构建禁用，
  样例脚本跳过）；开启 RUN_TENSOR 后，类成员以字符串字面量初始化 tensor 成员
  时得到 null tensor 占位而非转换值。历史遗留标记（树中多年）。
- **日期**: 2026-11-17（TODO 痕迹全量清扫轮定性）
- **状态**: open（在码标记已按政策摘除，缺口转工单跟踪）

## 观测行为

`lang/c/vm/core/ops/class_ops.cc` 类成员初始化路径：成员值类型为字符串时，
tensor 成员落 `Slot::Tensor(nullptr)` 占位——字符串值到 tensor 值的转换从未
实现。原在码标记（`// TODO(xmoqian): convert string value to tensor value
later.`）按无在码标记政策摘除，缺口转本工单。

## 影响

RUN_TENSOR 构建下，`class T { t = "shape-hint" }` 形态的字符串成员初始化静默
产出 null tensor；脚本侧无错误提示。转换语义（按 shape-hint 解析/报错）需
设计决定后实现。

## 复现命令

```bash
bash build.sh -r          # RUN_TENSOR 构建
# 类成员以字符串字面量初始化 tensor 成员 → Slot::Tensor(nullptr) 占位
```

## 根因方向

class_ops.cc 成员初始化的 Slot 分派未覆盖 字符串→tensor 转换分支；实现需
先决定转换语义（shape-hint 解析、显式报错、或维持占位并文档化）。
