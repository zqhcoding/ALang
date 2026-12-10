# Issue #395: [time·高] time.sleep 超过 ~49.7 天协程路径立即返回（longSecs 从未赋值）

- **分类**: time 模块（大时长契约）
- **风险**: 高（`co { time.sleep(1e8) }` 立即完成——注释承诺线程池全精度回退，实际睡 0 秒）
- **日期**: 2026-11-30
- **状态**: resolved（2026-12-10，修复提交 `aee13ac5e`，长睡眠回退守卫通过）。

## 现象

协程路径 `secsMs > UINT32_MAX` 走线程池回退：提交的闭包睡 `tc->longSecs`，而该字段从未被赋值（TimeAsyncContextNew 为 calloc → 0.0）→ sleep_for(0) 立即 onComplete 唤醒。顶层脚本作为 mainCoro 也走该路径。既有测试 `test_time_errors.al` 因"会睡数月"跳过该分支，掩盖了缺陷。

## 影响

长定时任务（冷却、定时清理）静默提前执行；守卫缺口使该分支零覆盖。

## 修复方向

提交前 `tc->longSecs = secs`；守卫改为可取消的长睡探针（发起后立即 cancel/退出，断言未提前唤醒）。记录该分支为已覆盖（取消线程池 sleep 的守卫模式）。

修复已写入 `longSecs`，`tests/time/test_time_long_sleep_fallback.al` 通过。
