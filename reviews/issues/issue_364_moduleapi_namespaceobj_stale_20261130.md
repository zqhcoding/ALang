# Issue #364: [api·高] 原生方法调用后 namespaceObj 不还原：后续命名空间级调用操作已释放/错误接收者

- **分类**: 模块 API（api 结构状态管理）
- **风险**: 高（临时接收者释放后，同线程后续命名空间级调用在已释放对象上 GetAttr（UAF）；或注册表状态落到错误对象）
- **状态**: resolved（2026-11-30，本提交）：三处调用面统一保存/还原 namespaceObj——InstCallMethod 原生分支与 InstCallMethodKw 原生分支用局部 RAII guard 在全部退出路径还原前值（对齐 RunNativeFinalizer 的做法）；CallNative 在克隆侧传播调用方的 namespaceObj（kw 接收者抵达并行克隆）并在退出时还原克隆的稳定值（克隆按线程缓存，临时接收者不再跨调用残留）。
- **证据**: A/B——守卫用"提取 callable 后经 DoCall 调用"的观测路径（该路径不触碰 namespaceObj）：旧二进制在丢弃临时接收者后读到 stale namespaceObj（断言失败）；修复后 tests/native_module/test_native_namespaceobj_restore.al 过（单次 + 20 轮交替 churn 后均见模块命名空间）。焦点回归 --only native_module 四轮 22 全 PASS。
- **日期**: 2026-11-30

## 现象

`InstCallMethod` 原生分支把 `apiStruct->namespaceObj = obj` 且无保存/还原（作者自己在 `RunNativeFinalizer` 里对该字段做了保存/还原并注释了风险）。常见调用形态 `mod.func(...)` 编译为 `LoadAttr + InstDoCall`（不触碰 namespaceObj），只有方法形态写它。单 worker 模式污染共享 api 结构；并行模式污染持久化缓存的每线程克隆。`socket.tcpConnect(h,p).close()` 后临时接收者释放，克隆内残留悬垂指针；下一次 `socket.tcpListen` 经 `api->GetAttr(api, api->namespaceObj, 注册表键)` 读已释放内存，或把监听注册表挂到错误对象上（关闭清扫扫不到）。

## 影响

链式/临时接收者写法 + 后续命名空间调用 = UAF 或状态错挂。

## 修复方向

方法原生分支保存/还原 namespaceObj（对齐 RunNativeFinalizer 的做法），或调用后置回模块命名空间。守卫：`socket.tcpConnect(...).close(); socket.tcpListen(...)` 序列探针 + ASan；错挂面用"监听器关闭清扫"断言。
