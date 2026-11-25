# Issue #294 — [vm/ops] 类成员字符串值转 tensor 的转换缺口：Slot::Tensor(nullptr) 占位

- **分类**: 运行时（tensor 图运行时 × 类成员初始化）——功能缺口（RUN_TENSOR 构建面）
- **风险**: **低**——RUN_TENSOR 特性关闭时零影响；开启后历史行为为静默 null
  tensor 占位。
- **日期**: 2026-11-17（TODO 痕迹全量清扫轮定性）；2026-11-25 收口
- **状态**: resolved（2026-11-25）

## 观测行为（定性修正）

历史标记位于 `ConvertConstType(ConstType, const std::string&)` 重载内。复查
确认该重载**零调用方**——全部 37 处调用点走 `(const Constant&)` 重载，编译器
常量记录取字面量自身类型，tensor 类型常量根本不会进入流水线。工单原前提
（静默 null tensor 占位）属死代码标记，实际脚本侧两条形态均早已在编译期
报错：

- 局部变量形态 `t : tensor = "shape-hint"`：stmt_assign.cc 标注赋值路径的
  `ValidateTypeAnnotation` 拦截（既有行为）。
- 类成员形态 `class T { t : tensor = "shape-hint" }`：类体成员此前**无**
  编译期校验（成员收集不走 stmt_assign 路径），字面量经常量路径落到
  `(Constant&)` 重载的 `default:` 分支抛 "unexpected constant type"——运行期
  报错而非静默，但报错时机晚且文案不带标注语境。

## 收口内容

1. **编译期前置**：stmt_class.cc 类体成员收集新增与局部变量同等的
   `ValidateTypeAnnotation` 校验——tensor 成员接字符串字面量在前端即报
   "type mismatch for variable 't': expected 'tensor' but inferred 'str'"，
   两条形态（局部/成员）报错时机与文案统一。
2. **死代码摘除**：`ConvertConstType(ConstType, const std::string&)` 重载
   （含原 null tensor 占位行）零调用方，整体删除。
3. **运行期保险**：`(Constant&)` 重载新增 `ConstType_tensor` 显式分支、
   `InstNewObject` 默认值填充新增 `varTypes` 检查，均抛 TypeError（带
   tensor() 内建指引）——即使未来编译器改动让 tensor 常量进入流水线，运行
   侧也不再静默。

## 复现命令（验证）

```bash
printf 'class T {\n    t : tensor = "shape-hint"\n}\n' > /tmp/member.al
output/bin/al /tmp/member.al   # AL2001 type mismatch for variable 't': expected 'tensor' but inferred 'str'
printf 't : tensor = "shape-hint"\n' > /tmp/local.al
output/bin/al /tmp/local.al    # 同上
bash tests/run.sh --test tests/class/test_class_tensor_member_const_init.al
```

守卫：`tests/class/test_class_tensor_member_const_init.al`（子进程负编译
形态——坏脚本无法存活于守卫自身编译单元，父进程写入临时文件、子解释器
运行、断言 AL2001 文案出现且成功标记缺席）。类目 58/58 ×3 轮通过。
