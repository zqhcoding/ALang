# Issue #345: [fs·高] copyTree 配额预检与拷贝共享 visited 集合：无环链接误报 ELOOP；菱形链接被拒；死字段与错误归因

- **分类**: fs 模块（copyTree follow 模式状态管理）
- **风险**: 高（配额开启 + followLinks=true 时无环树复制失败，且目标根已创建；菱形链接在任何配额下被误拒）
- **日期**: 2026-11-30
- **状态**: resolved（2026-11-30。修复：预检与 walk 各用独立栈；follow 防环改为递归栈 in-stack 语义（enter/erase），菱形展开两次、祖先链接拒绝；删除死字段 bytes；walk 目标侧失败（建目录/拷文件）改附目标路径。探针双臂复现后转绿；守卫 `test_fs_copy_tree_links.al` 补菱形通过、自环 loop 消息 + errno + 目标未建、quota+followLinks 通过与预算拒绝两臂（子夹具 `copytree_follow_child.al`），`test_fs_quota_families.al` 同跑绿）

## 现象

`CopyTreeState.visited` 在入口插入 src（`fs_adapter.cc` copyTree 入口），配额预检 `CopyTreeMeasure` 对 follow 的目录链接目标插入同一 key，随后 `CopyTreeWalk` 再次 insert 同 key 失败即抛 "symlink loop detected while following links"。两处 insert 均不出栈（递归返回不清除），因此：

1. 配额 + followLinks：任何目录符号链接都触发假 ELOOP，且抛出发生在 `create_directory(dstPath)` 之后，目标残留空目录；
2. 无配额：`cur -> v2` 与 `stable -> v2` 两个链接指向同一目录（菱形），第二个被当环拒绝；
3. `CopyTreeState::bytes` 只写不读（与"计入配额"的注释不符）；
4. walk 错误把 `*st.origSrc` 当 `.path` 附给目标侧失败（如"failed to create a directory"）。

## 影响

配额与 followLinks 组合不可用；合法树复制被拒并留半成品。现有守卫未覆盖（无配额守卫 `test_fs_copy_tree_links.al`、配额守卫 `quota_family_child.al` 无链接），故恒绿。

## 根因方向

配额预检（后加）复用了 walk 的 visited 集合作防环账本；防环账本需要路径栈语义（进出递归增删），集合语义只能表达"全局只访问一次"。

## 修复方向

预检与 walk 各用独立状态；follow 模式防环改为沿当前递归栈的 in-stack 判定（或 enter/leave 增删）；删除或落实 bytes 字段；walk 错误按失败侧归因 `.path`。守卫补：配额 + followLinks 无环通过、菱形链接通过、真环仍拒绝且目标未建。
