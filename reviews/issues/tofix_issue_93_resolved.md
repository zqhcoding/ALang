# tofix_issue_93 — waitAll/waitAny 纯 int 列表跳过句柄校验

- **根因**: List::intMode 把纯 int 列表存进 intElements（elements 为空），IntrinsicWaitAll/IntrinsicWaitAny 直迭代 arr->elements，循环体零次执行，校验整体旁路（waitAll 静默返回 []，waitAny 误报 ValueError）
- **修复**: 两个内置于校验循环前调用 arr->FlushIntElements()（与 channel 等路径同规范入口）
- **验证**: tests/coroutine/test_wait_intlist_typeerror.al（waitAll([1,2]) / waitAll([1]) / waitAny([1]) / 混合 / str 元素全 TypeError）
- **验收**: 待蓝军回归
