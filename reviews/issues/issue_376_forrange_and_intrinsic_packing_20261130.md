# Issue #376: [vm·高] for-range 单参特化无类型检查；内置调用打包歧义（仅关键字 sorted 按垃圾槽分发；≥2^20 字面量碰撞）

- **分类**: 编译器 lowering + VM（静默错误代码）
- **风险**: 高（`for i : range(2.5)` 循环 3 次、`range("x")` 静默 0 次；`sorted(key=f)` 把字符串槽当内置描述符按地址低字节分发——可能直接 exit(0)；百万元素字面量错码）
- **日期**: 2026-11-30
- **状态**: tofix（2026-11-30，读码确证两处解码；P1 批次）

## 现象

1. 单参 `for i : range(n)` 特化为计数循环：边界未做 int 检查即进 `Compare LessThan`——float 边界数值比较通过（多循环）、str/bool/void 边界落入排序 false 兜底（零次循环、无诊断）；与调用形式（TypeError）不一致；阴影名 `range` 也不解析（特化按拼写匹配）。
2. 内置调用 offset 打包：`(0 << 20) | 1` 与"位置 1 参"无法区分——`sorted(key=f)`/`sorted(reverse=true)` 被 VM 当位置 1 参调用，`crbegin()+1` 取到的槽是关键字名字符串，`GetIntrinsic()` 读其地址低字节（0/8/16…72 均是合法内置 id）→ 分发到 bool/dict/exit/… 随机内置（`exit` 直接退出进程）。
3. 容器字面量以元素数为 offset 发 `Inst_CallIntrin`：≥2^20 时高位被解码为 posCount（`[百万元素]` → posCount=1 的错误分发）。

## 影响

仅关键字的内置调用是合法源码；巨型字面量合法但罕见。分发到 `exit` 的形状使程序静默退出。

## 修复方向

打包格式修订（pos==0 时改用独立编码或专用 opcode）；VM 对可疑 offset 加合法性检查（栈槽非内置即 TypeError）；for-range 特化前做 int 静态校验或回退通用形式；编译器对 ≥2^20 字面量拒绝（指引拆分）。守卫：`sorted(key=)`/`sorted(reverse=)`、float/str 边界 for-range、（编译期）超大字面量拒绝。
