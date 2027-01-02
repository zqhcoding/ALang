# issue_583: Windows MSVC 构建断裂：os 适配器头文件使用未包含的 HANDLE，作业对象函数为内部链接

- **类别**: 构建 / 平台（modules/os/os_adapter.h、modules/os/os_adapter.cc、modules/os/os_adapter_win.cc）
- **风险**: 高（HEAD 在 Windows 上无法构建，os 模块编译与链接两处失败；macOS 与 Linux 不受影响）
- **日期**: 2026-12-30
- **状态**: resolved（2027-01-02 审计方验收通过）
- **原状态记录**: tofix（2026-12-30 开发方修复完成，待审计方验收；原状态 open）

## 现象

Windows 构建主机在树 `8bbf8df53` 上执行（编译器输出中的路径以占位符代替） `powershell -File build.ps1 -i`，os 模块编译失败。决定性证据（MSVC 输出，
摘自构建日志）：

```
<checkout>\modules\os\os_adapter.h(67,1): error C4430: 缺少类型说明符 - 假定为 int。注意: C++ 不支持默认 int
<checkout>\modules\os\os_adapter.h(67,8): error C2146: 语法错误: 缺少";"(在标识符"OsWinCreateKillOnCloseJob"的前面)
<sdk>\um\winnt.h(712,15): error C2378: "HANDLE": 重定义
```

在头文件的 `#ifdef _WIN32` 块内临时加入 `#include <windows.h>` 后，编译通过，链接失败：

```
os_adapter_win.obj : error LNK2019: 无法解析的外部符号 "void * __cdecl OsWinCreateKillOnCloseJob(void *)"
    ，函数 OsSpawnWin 中被引用
<checkout>\build\modules\os\Release\os.dll : fatal error LNK1120: 1 个无法解析的外部命令
```

把 `os_adapter.cc` 第 440 行的 `static` 前置声明去掉后，同一树增量构建通过（临时改动仅用于让验证机得到可运行的
二进制，验证后已还原，未进入任何提交）。

## 根因

1. `modules/os/os_adapter.h:67` 在 `_WIN32` 下声明 `HANDLE OsWinCreateKillOnCloseJob(HANDLE process);`。该头文件只包含
   `lang_module.h`（C11 接口头）与标准库头，没有任何翻译单元在包含它之前引入 `windows.h` 的类型，`HANDLE` 未定义。
2. `modules/os/os_adapter.cc:440` 以 `static HANDLE OsWinCreateKillOnCloseJob(HANDLE process);` 前置声明，第 3063 行的
   定义因此具有内部链接；`modules/os/os_adapter_win.cc:651` 对它的调用无法解析。

两处均由提交 `6202dd7b8`（fix(modules): reclaim the managed group at the wait endpoints）引入。该提交之后的三笔提交
（`4c53eabcd`、`c27ee8b3b`、`8bbf8df53`）没有 Windows 构建记录。

## 影响

Windows 验证机的发布构建与 ASan 构建均无法产出解释器，所有 Windows 专属问题单的实机验收在修复前无法进行。与
2026-11-20 轮的 #300、2026-12-23 轮的 #556 属同一类问题：平台宏切分后没有在三个平台上构建。

## 修复方向

1. `os_adapter.h` 的 `_WIN32` 块内包含 `<windows.h>`，或把声明改为不依赖 `HANDLE` 的形式。
2. 去掉 `os_adapter.cc` 中前置声明的 `static`，使定义与头文件声明同为外部链接。
3. 修复提交必须在 Windows 构建主机上得到构建返回码 0。

## 复现命令

```
cd <checkout>（Windows 构建主机，树 8bbf8df53）
powershell -NoProfile -ExecutionPolicy Bypass -File build.ps1 -i
```

守卫：Windows 构建返回码即守卫（与 #556、#564、#567 相同，编译期断裂无法写成仓库内用例）。

## 验收标准

1. Windows 构建主机上 `build.ps1` 全量与增量构建返回码为 0。
2. `tests/os/test_os_group_reclaim.al` 与 `tests/os/test_os_spawn_edges.al` 在 Windows 上通过。
