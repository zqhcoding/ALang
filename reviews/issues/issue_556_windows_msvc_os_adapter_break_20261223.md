# 556 — [构建/高] 上游 verification-runtime 批次引入 Windows MSVC 构建断裂（os 适配器两处）

- **分类**: 构建（原生模块 os 适配器的 MSVC 编译）
- **风险**: 高（Windows 验证轮与任何 Windows 构建自该提交起无法产出二进制；macOS/Linux 不受影响）
- **日期**: 2026-12-23
- **状态**: tofix（2026-12-23 修复已落库，等待审计方验收）

## 现象（实测，Windows 主机全量验证轮构建日志，7362c75d3 树）

`build.ps1` 失败（BUILD_RC=1），MSVC 报错四处，全部位于 `modules/os`：

```
os_adapter_win.cc(589,8): error C2660: "BuildSpawnArgv": 函数不接受 4 个参数
os_adapter.cc(2928,26): error C2664: "U8ToWide(const char *)": 无法将参数 1 从
  "std::basic_string<char>" 转换为 "const char *"
os_adapter.cc(2934,35) / (2935,34): 同型
```

引入提交为 verification-runtime 批次的 `fd7874038`（feat(modules): add managed process
creation and runtime hooks to the native modules）：该批次给 `BuildSpawnArgv` 追加了
`what`/`allowEmpty` 两个参数（os_adapter.h:23，POSIX 调用点 os_adapter.cc:2519/2866/3089
已同步），但 Windows 专属实现 `OsSpawnWin`（os_adapter_win.cc:589）的调用点漏改；同批新增
的环境过滤与策略通道代码把 `std::string` 直接传给只接受 `const char *` 的
`U8ToWide`（modules/common/utf8_util.h:37，无 std::string 重载）。macOS 构建不含这两段
Windows 分支，故本机全绿不可见——与 #300/#170 同类的平台构建断裂。

## 修复

- `os_adapter_win.cc:589`：`BuildSpawnArgv` 调用补齐 `"spawn", false`（与 POSIX 站点
  os_adapter.cc:3089 的 os.spawn 语义一致：裸列表全量 argv，必须非空）。
- `os_adapter.cc:2928/2934/2935`：`std::string` 实参补 `.c_str()`，与文件内既有调用点的
  形态一致（utf8_util.h 不加重载，保持单签名）。

## 复现命令（Windows 主机）

```
cd <checkout>
powershell -NoProfile -ExecutionPolicy Bypass -File .\build.ps1
# os.vcxproj 四处 C2660/C2664
```

## 验证

macOS `--only os` 三轮全绿（修复不涉及 POSIX 分支语义）；Windows 侧以修复后的验证轮构建
RC=0 为准（构建产物随下一轮补记）。

状态改为 tofix：修复已落库，等待审计方验收。
