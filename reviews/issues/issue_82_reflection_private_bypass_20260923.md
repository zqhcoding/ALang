# Issue #82 — 反射四件套绕过私有成员保护：setattr 可从外部改写模块/类私有状态

- **分类**: VM 访问控制 / 语言契约
- **风险**: 高（保护边界可被公开 API 完全绕过，含写入）
- **日期**: 2026-09-23
- **状态**: resolved（2026-09-27 蓝军验收通过，守卫转正；修复提交见 git log）

## 复现测试用例

- `tests/module/test_reflection_private_bypass.al` — **RED 守卫**（getattr 直接读到 `_secret` 即失败）。

## 现象（全部实测）

| 形态 | 结果 |
|---|---|
| `getattr(mod, "_secret")` | **返回 "internal data"**（模块私有状态泄漏）|
| `setattr(mod, "_secret", "HACKED")` | **写成功**——模块私有状态被外部改写 |
| `getattr(instance, "_gold")` / `setattr(instance, "_gold", 1)` | 类私有属性同样可读/可写 |
| `vars(mod)` | 返回含 `_secret/_PrivFn` 的完整属性 dict |
| `dir(mod)` | 私有名字进入枚举列表 |
| `hasattr(mod, "_PrivFn")` | true（存在性泄露）|

对照：直接 `.attr` 语法被编译期正确拒绝（`cannot access private member '_secret' of module`）。

## SPEC 引用

- `A_LANG_SPECIFICATION.md` §12.1.10（行 5069-5095）：「从外部访问 `_` 开头的成员会导致**编译错误和运行时错误**」——反射 API 即外部访问。
- `A_LANG_SPECIFICATION.md` §18.6 getattr/setattr 行未声明任何隐私豁免。

## 源码证据

- `lang/c/vm/vm.cc:11567-11625`（intrinsic 分派）：`getattr` → `FindObjectAttr`、`setattr` → `SetObjectAttr` 直达，**无 `CheckPrivateAccess` 调用**。
- 对照：下标/属性指令路径 `VM::CheckPrivateAccess`（vm.cc:5744-5771）有模块/类两级运行时校验——两条属性访问路径校验不对称。
- `vars`/`dir`/`hasattr` 同样走无校验路径。

## 危害

- `_` 私有契约对任何能调用反射 API 的代码形同虚设；`setattr` 允许外部**篡改**模块内部状态（如配置、句柄表），破坏不变量。
- 与编译期拒绝形成「假保护」：同一访问换一种写法即失效。

## 修复建议

`getattr/setattr/delattr/hasattr/vars/dir` 的对象/模块命名空间分支统一前置 `CheckPrivateAccess`（或提取共享的 `AccessObjectAttr` 守卫入口）；对 `vars/dir` 决策私有成员应剔除还是整体拒绝（Python 惯例：name-mangling 防意外而非硬隔离；ALang 的 `_` 契约是硬隔离，建议 vars/dir 剔除私有名并同步 SPEC §18.6）。
