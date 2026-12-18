# tofix_issue_500 — 弱引用方式补全：函数/闭包、协程句柄、迭代器与弱容器弱侧

- **对应缺陷单**: `reviews/issues/issue_500_universal_weak_reference_requirement_20261217.md`
- **状态**: 2026-12-17 开发方实现主体范围，待审计方验收；盘点表中"异常信息、张量"两行仍待探针确认

## 实现内容

### 函数与闭包（核心缺口）

`CallableExt`（函数/闭包、图、类值的 C++ 存储，手工引用计数）增加弱引用挂接：

- 标志字 `weakFlags` 镜像 GC 头的弱位：`kWeakReferedBit` 在首次挂接时置位，让热的释放路径对从未被
  弱引用过的对象完全跳过登记表；`kWeakDyingFlag` 在分片锁下先于清理置位。
- `CallableExt::release` 在引用计数归零时先经登记表清空全部弱侧再 delete。
- 登记表（`WeakRegistry`）的键扩展为原始地址，同时服务 GC 头目标与 callable 目标；条目仅在存在挂接
  节点时存在，销毁路径清空并擦除，两种目标的存活地址不会撞键。
- callable 升级协议：分片锁下校验 dying 标志与引用计数，`fetch_add` 的返回值在构造上关闭
  "最后一次减量与升级加一"的窗口（prev 为 0 即归还单位并拒绝）。
- 升级按节点记录的槽类别重建 `Slot::Function/Graph/Class`（升级单位即槽的单位，构造器不另加）。
- `weakref()`、`weak` 属性、弱容器弱侧三条路径全部接入 callable 目标；属性读取（点号、反射、
  原生 GetAttr）与方法调用的属性回退路径统一走按节点类别路由的升级入口。

### 此前批次（同一需求的其他行）

- 协程句柄与迭代器（GC 头目标）与字符串/bytes（弱容器弱侧）接入三种弱引用形式（独立提交）。
- `getattr`/`vars`/原生 `GetAttr` 解包 weak 属性（独立提交）。
- JIT 构造路径补齐 weak 属性包装（独立提交）。
- `debug.setHook` 补对称注销（独立提交）。

## 规范

中英文同步：弱引用适用类型表加函数（含图与类值）；§6.5 的"函数不支持弱引用"表述改为"隐式捕获一律
强引用"，互递归拒绝保留，替代写法加入 weakref 句柄改写；匿名自捕获一节加入 weakref 自调用改写；
弱容器弱侧类型同步。模块级定义的函数按模块命名空间保留设计存活到进程结束，其弱引用永不失效
（§15.5 注明）。

## 验证记录

- 守卫 `tests/gc/test_gc_weakref_callable.al`：闭包弱引用解析与调用、匿名自捕获环经 weakref 改写后
  可回收、具名互递归的 weakref 改写形态可回收、weak 属性与弱容器持有闭包、类值升级后可构造、标量
  仍拒绝；rc 与 cycle 两种模式多次运行通过。
- 既有守卫全量复跑通过（weakref、weak_attr、weak_containers、weak_container_operators、
  weakref_coro_iter、weak_attr_reflection、weak_attr_jit）。
- gc、native_module、coroutine 三类聚焦回归（七轮形态）：297×3 + 213 + 84×3 全绿。
- 内存套件 30/30 通过。
- 实测备注：模块级 `function` 定义（含无捕获闭包的方法缓存形态）存活到进程结束，弱引用随之不失效；
  守卫的死亡断言均使用函数帧内创建的闭包。

## 待审计方

- TSan 构建下跑 callable 弱引用守卫与 gc 聚焦套件（升级与销毁路径的并发协议）。现状：callable 在
  内的弱引用家族七守卫已在 TSan 二进制下通过、零竞争报告（见
  `reviews/issues/issue_516_tsan_mem_suite_sigsegv_20261218.md` 的记录）；gc 聚焦套件维度随 #516
  的法证扫描修复恢复可用，待审计方按 `docs/agents/tsan.md` 的流程复核。
- ASan 构建复跑内存套件。

## 盘点表收窄（2026-12-18 探针）

"异常信息"一行实测定性：内部错误进入 catch 的异常信息值可以存储（`box.e = e`、`.message`/`.className`
可读），但异常信息不持有用户对象引用——`panic(v)` 的载荷经 `recover()` 返回原始值本身（实测
`<object:Victim2>`），内部错误的载荷为 void，因此异常信息不可能作为引用环上的节点，不需要弱引用方式，
按"不能成环"关闭。余下仅"张量"一行待 `build.sh -r` 构建下确认。

"复活对象"相关：#505 第 1 项经探针确认为真实缺陷（复活后新建弱引用不工作），拆立 #515 并修复，
函数弱引用的完备性至此覆盖复活场景。
