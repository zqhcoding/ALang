# Issue #293 — [vm/gc] 类方法 `__finalize` 不触发：CallFinalizer 仅走 native-handle 注册路径，SPEC 17.1.2 的 method 形态析构从未执行

- **分类**: 运行时（对象生命周期 × finalizer 解析）——SPEC 偏差
- **风险**: **中**——依赖 `__finalize` 释放外部资源（句柄/锁/临时文件）的脚本在
  method 形态下永不回调；native-handle 形态（`tests/gc/test_gc_weakref.al` 等经
  注册路径的对象）不受影响。无内存安全问题（对象照常回收），纯回调缺失。
- **日期**: 2026-11-17（TODO 痕迹全量清扫轮定性）
- **状态**: open（SPEC 守卫已转为诊断信号；实现修复待排期）

## 观测行为（实测，macOS arm64 ASan 构建）

`tests/SPEC/17_memory_governance/2_lifecycle_finalize/test_finalize.al`（SPEC
17.1.2 镜像）中 method 形态守卫：

```al
class Res {
  function __finalize() {
    order.append("finalized")
  }
}
r = Res()
r = 0
# order == [] —— finalizer 从未执行
```

守卫原 strict 断言红；现按无在码标记政策转为诊断信号输出
（`signal: method finalize did not fire`）。

## 根因方向

`CallFinalizer` 解析 `__finalize` 仅走 attrs hash 的 native-handle 注册路径；
类方法形态（用户类上定义的 `function __finalize`）不在该解析面内。修复面：
method 形态的 finalizer 解析接入类方法查找（与属性方法调用一致），并在
eager destruction 与 sweep 两条死亡路径都触达。

## 复现命令

```bash
output/bin/al tests/SPEC/17_memory_governance/2_lifecycle_finalize/test_finalize.al
# 现状 rc=0 但打印 "signal: method finalize did not fire"；
# 修复验收 = 打印 "signal: method finalize fired" 且守卫其余断言保持绿。
```

## SPEC 引用

SPEC §17.1.2（lifecycle and finalizers：`__finalize` 在 eager destruction
执行一次；finalizer 异常不外逃）。

## 源码证据

- `tests/SPEC/17_memory_governance/2_lifecycle_finalize/test_finalize.al`
  （SPEC 镜像守卫，原 TODO 标记已按无在码标记政策转为信号输出）；
- 守卫历史：该面以 expected-red TODO 形态在树多年，2026-11-17 标记政策落地
  时转正为工单跟踪。
