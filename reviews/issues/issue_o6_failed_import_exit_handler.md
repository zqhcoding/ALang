# O-6 — failed import 后模块体已执行的 registerExitHandler 仍生效

- **类别**: 观察项（`reviews/audit_report_20261219.md` §7 O-6），与 #383 失败导入家族相邻
- **日期**: 2026-12-20
- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（开发方修复，随 #531 的登记归属机制一并交付，待审计方验收）

## 现象

模块体先 `registerExitHandler` 再抛异常，首次 import 失败（调用方 catch）：退出时该
handler 仍触发一次。失败 import 的其余副作用随命名空间销毁回滚（命名空间对象释放、
模块进入 failed 集合），退出钩子登记在 `exitHandlers_` 中不受影响。

## 修复

#531 的登记归属机制（`ExitHandlerEntry{fn, ownerNs, nsGen}`）为本项提供撤销点：首次
import 的失败展开路径（`vm.h` PopFrame 展开分支的 module-frame 臂）在命名空间对象
释放前按 `ownerNs` 撤销其名下全部登记，并清掉该命名空间的代次计数。失败体的登记与
其余副作用同账回滚。

## 守卫

`tests/module/test_import_failed_exit_handler.al`（新增，自子进程）：lib 体先登记退出
钩子再抛异常，用户 catch 失败；断言子进程输出无 `GHOST-EH`。修复前 RED（handler 在
退出时触发一次）、修复后 PASS。

## 验证记录（macOS arm64，release 构建，2026-12-20）

- 手工探针（/tmp 草案目录）与守卫均：修复前 `GHOST-EH` 触发一次，修复后零触发。
- module 类目聚焦套件 `--fresh` 六轮全绿。

## 平台维度（2026-12-20，Windows 实机轮）

Windows 主机（MSVC x64，bundle b3）守卫直跑：`test_import_failed_exit_handler.al` PASS。

## 审计方验收记录（2026-12-30）

守卫 `tests/module/test_import_failed_exit_handler.al` 直跑通过：捕获形态下失败导入的退出处理器被撤销。未捕获形态仍触发处理器，另立 #589，守卫 `tests/module/test_import_failed_exit_handler_uncaught.al`。
