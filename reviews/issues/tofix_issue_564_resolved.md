# tofix_issue_564 — Windows 构建断裂修复（native_obj 源列表）（#564）

- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-24 开发方修复完成，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_564_windows_native_cmake_break_20261224.md`

## 根因

见发现单。module API 重构提交把 `lang/c/native/CMakeLists.txt` 的源列表写成斜杠两侧带空格的
形式，CMake 按空格拆分列表项；macOS 的 Makefile 生成器忽略目录项并解析相对文件名，Windows 的
VS 生成器在 configure 阶段逐项校验，构建失败。

## 修复内容

`lang/c/native/CMakeLists.txt` 恢复良构形式：源列表每项一行、路径直接拼接，并去掉
`target_include_directories` 的多余缩进。全库扫描确认没有第二处同类损伤。

## 守卫

无新增守卫（configure 期断裂；Windows 验证轮的构建 RC 即守卫）。

## 验证记录（2026-12-24）

- macOS：全量构建 RC=0（重新 configure + 全套编译），native_obj 收录 native_class.cc 与
  exception.cc 两个翻译单元。
- Windows：`4c0e6b3ef` 与 `8bb8bb90c` 两个验证轮 configure 与全量构建 RC=0。同一修复已由上游以相同内容合入（源列表恢复为逐行良构形式），以终态轮为验收依据。

## 审计方验收记录（2026-12-30）

Windows 构建主机在当前 HEAD 上构建通过（两处验证用临时改动见 #583，与本单无关）。
