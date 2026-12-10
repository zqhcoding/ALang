# Issue #393: [coro·中] 失败 co 永久占用协程配额；SpawnFunctionCoro 绕过配额；co mod.func() 接收者槽泄漏

- **分类**: coroutine（配额与栈平衡）
- **风险**: 中（配额被失败尝试耗尽后全部 spawn 永久被拒；handler 协程无上限；每次特定形态 spawn 滞留一个槽）
- **日期**: 2026-11-30
- **状态**: resolved（2026-12-10，修复提交 `a03f88f4c`，聚焦守卫通过）。

## 现象

1. `co` 入口先 `liveCoroCount_.fetch_add(1)` 再做全部校验；递减只在 FinishCoro：callee 非函数/图/graph 生成器/方法缺失/arity/缺参/参数类型等任何抛错路径都泄漏一个配额单位——`--max-coroutines=8` 下 8 次失败尝试后永久 "coroutine limit exceeded"。
2. `SpawnFunctionCoro`（http server handler 模式用）无配额检查也不计数：配额宿主跑 handler 服务即无界生成。
3. `co mod.func(1)`（字节码模块函数无 this）/`co obj.attrFn(1)`（运行期绑定的普通函数）走函数分支只弹实参与名字槽，编译器压栈的接收者滞留——每次 spawn 栈多一个槽（模块命名空间同时被钉住），循环下 RSS 单调涨。

## 修复方向

配额增减配对（失败路径递减或改为校验后增加）；SpawnFunctionCoro 纳入配额；无 this 分支补弹接收者槽。守卫：失败 spawn N 次后成功 spawn（现配额守卫只用成功 spawn 钉）、handler 模式 + 配额、两形态 spawn 长循环栈深/RSS 稳定。
