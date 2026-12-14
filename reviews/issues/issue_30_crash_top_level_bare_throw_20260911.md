# Issue #30: 模块顶层 catch 中裸 `throw` 重抛丢失当前异常（SystemExit 退出码不传播）

- **分类**：虚拟机运行时 bug（异常 × 模块帧）
- **风险等级**：高（异常类型与退出码静默丢失，降级为空 RuntimeError）
- **日期**：2026-09-11
- **状态**：resolved（2026-09-12 专项完成。实现修复或 SPEC 更新已完成，记录见 reviews/issues/summary.md）
- **发现来源**：`reviews/spec_audit_20260911.md` §A3

## 现象

模块顶层（入口脚本作用域）的 catch 块中裸 `throw` 重抛时，当前异常丢失，变为空消息 `RuntimeError`，退出码变为 1：

```al
import sys
try {
    sys.exit(3)
} catch e {
    throw
}
```

实测（基线 `78cdcb41`）：

```
/tmp/c3.al:5:5: RuntimeError:
        throw
        ^~~~~
EXIT=1
```

预期（SPEC §27.5.2）：SystemExit 类型保留、退出码 3 传播。函数帧内的裸重抛行为正常（类型与值均保留），仅模块帧路径损坏。

## 复现

```bash
printf 'import sys\ntry { sys.exit(3) } catch e { throw }\n' > /tmp/c3.al
./output/bin/al /tmp/c3.al   # 实际 exit 1 + 空消息 RuntimeError；预期 exit 3
```

## 源码证据

- `lang/c/vm/vm.cc:14713` — `VM::InstThrow(ssize_t offset)`；offset == -1 的裸重抛路径取 `thrownValue_`。
- 模块帧（入口脚本顶层）执行路径上该值并非存活的当前异常（未被设置或已被清除），导致重抛降级为空 RuntimeError。协程路径（`vm.cc` RunCoroSlice 异常处理段）才有 className/extAttrs 的保留逻辑。
- SPEC §27.4："裸 throw：在 catch 块内重新抛出当前异常，保留类型"；§27.5.2 SystemExit 示例正是在模块顶层 catch 中 `throw # 重抛以传播退出码`。

## 危害

- 脚本以 `try { sys.exit(N) } catch { ...; throw }` 实现"清理后按原退出码退出"的惯用法完全失效，一律变成 exit 1，调用方（CI/编排）无法区分失败原因。
- 与 §27.4 的通用承诺矛盾：用户无法预判顶层与函数内行为不一致。

## 修复方案建议（供开发者合入）

1. 模块帧异常处理进入 catch 前将当前异常持久化（对齐协程路径的做法：保存 value/className/extAttrs），裸重抛（`InstThrow` offset=-1）优先取该存活异常。无存活异常时保持现状报错，但消息应明确（如 "rethrow: no active exception"）。
2. 守卫测试：模块顶层 `catch { throw }` 重抛 SystemExit 断言退出码与类型保留。函数帧内重抛回归不变。

## 关联

- 审计报告 `reviews/spec_audit_20260911.md`。SPEC §27.5.2 文档侧描述正确（实现未达标），文档不动。异常目录其余失实项归 issue #49
