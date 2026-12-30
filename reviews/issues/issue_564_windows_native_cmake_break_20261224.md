# 564 — [构建/高] module API 重构批次的 Windows 构建断裂（native_obj 源列表被空格拆散）

- **分类**: 构建（CMake 源列表 / Windows Visual Studio 生成器）
- **风险**: 高（Windows 验证轮在 CMake configure 阶段失败，无法产出二进制；macOS 的
  Makefile 生成器宽容，本机全绿不可见）
- **日期**: 2026-12-24
- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-24 修复已落库，等待审计方验收）

## 现象（实测，Windows 主机，树 `a764056c1` 验证轮构建，BUILD_RC=1）

CMake configure 阶段失败：

```
CMake Error at lang/c/native/CMakeLists.txt:1 (add_library):
  Cannot find source file:
    //
CMake Error at lang/c/native/CMakeLists.txt:1 (add_library):
  No SOURCES given to target: native_obj
CMake Generate step failed.  Build files cannot be regenerated correctly.
```

## 根因

module API 重构提交把 `lang/c/native/CMakeLists.txt` 的源列表写成了
`${CMAKE_CURRENT_SOURCE_DIR} / native_class.cc ...`：斜杠两侧带空格，CMake 把它拆成独立
列表项（目录项、`/`、裸文件名）。macOS 的 Makefile 生成器把相对文件名项解析回源目录并忽略
目录项，两个翻译单元照常编译，缺陷本机不可见；Windows 的 VS 生成器在 configure 阶段严格
校验每个源项，`//` 无法定位，整个构建失败。`target_include_directories` 一行同时带入了
多余缩进。

## 修复

`lang/c/native/CMakeLists.txt` 恢复良构形式：每个源一行、路径与文件名直接拼接
（`${CMAKE_CURRENT_SOURCE_DIR}/native_class.cc`），去掉 `target_include_directories`
的多余缩进。全库扫描确认没有第二处同类损伤。

## 复现命令

Windows 主机：`powershell -NoProfile -ExecutionPolicy Bypass -File .\build.ps1`
（configure 阶段失败）。

## 验证

macOS 本机全量构建 RC=0（configure 与全套编译）；Windows 以修复后验证轮构建 RC=0 为准
（随后补记）。
