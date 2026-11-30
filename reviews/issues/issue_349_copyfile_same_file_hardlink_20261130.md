# Issue #349: [fs·高] copyFile 同文件判定仅比较路径字符串：硬链接截断共享 inode；检查时机产生错误类型

- **分类**: fs 模块（copyFile 数据安全）
- **风险**: 高（硬链接/绑定挂载/APFS firmlink 场景下源被截断为空且调用假成功）
- **日期**: 2026-11-30
- **状态**: tofix（2026-11-30，提交审计发现，读码确证；P0 批次）

## 现象

同文件拒绝只做 `resolvedSrc == resolvedDst` 字符串比较（`FsCopy` 入口）。`ln a b; fs.copyFile(a, b)`：两字符串不同 → 无拒绝 → `fopen(dst,"wb")` 截断共享 inode → 源句柄读到 EOF → ok 保持 true，返回成功。结果：一个文件两个名字均为空。`srcStat` 已在手（st_dev/st_ino），从未比较。

附带：同路径检查先于源分类执行，`fs.copyFile(缺失路径, 同路径)` 现在报 OSError(EINVAL) 而非 FileNotFoundError；目录源报 EINVAL 而非 IsADirectoryError。

## 影响

静默数据丢失且假成功，比报错更危险。

## 修复方向

在源 stat 之后比较 `srcStat.st_dev/st_ino` 与 `stat(resolvedDst)`（存在时）；同路径检查移到源分类之后保持错误类型稳定。守卫补：硬链接拒绝且内容完好、消息含 same file、`.errno == 22`（对应票 #351 G4）。
