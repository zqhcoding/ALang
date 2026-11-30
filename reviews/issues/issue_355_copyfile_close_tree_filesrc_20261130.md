# Issue #355: [fs·高] copyFile 忽略 fclose(dst) 失败（截断假成功）；copyTree 以文件为源先建目标目录再失败

- **分类**: fs 模块（拷贝完整性）
- **风险**: 高（小文件在 close 时才真正落盘，失败被吞 → 目标空/短且报成功；文件源 copyTree 留残留目录）
- **日期**: 2026-11-30
- **状态**: tofix（2026-11-30，读码确证；P1 批次）

## 现象

同步拷贝循环后 `fclose(src); fclose(dst);` 返回值均被丢弃（协程 worker 路径同型）。源小于 stdio 缓冲时 `fwrite` 只入队，真实写在 `fclose(dst)` 内完成；其失败被丢弃，`ok` 保持 true，目标空/短而调用返回 void。同文件内 `writeFile` 已检查 `fflush || fclose`，copyFile 未对齐。另：copyTree 只检查 `exists(src)`，文件源时先 `create_directory(dstPath)` 再在迭代时报 ENOTDIR，目标残留一个带文件权限位的目录。

## 影响

磁盘满/EPIPE 场景拷贝假成功；失败状态残留垃圾目录。

## 修复方向

copyFile 检查两个 fclose 结果并报 OSError（对齐 writeFile）；copyTree 先验证源为目录再建目标。守卫：小文件 + 落盘失败注入（Linux `/dev/full` 或 FIFO 读端关闭）、文件源负向断言目标未创建。
