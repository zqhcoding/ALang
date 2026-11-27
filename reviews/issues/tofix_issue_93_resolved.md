# tofix_issue_93: waitAll/waitAny 遇到纯 int 列表时跳过了句柄校验

- **根因**: List::intMode 会把纯 int 列表存进 intElements，此时 elements 是空的。IntrinsicWaitAll/IntrinsicWaitAny 直接迭代 arr->elements，循环体一次都不执行，整段校验被绕过：waitAll 返回空列表 [] 而不报错，waitAny 报出错误的 ValueError
- **修复**: 两个内置函数在校验循环之前调用 arr->FlushIntElements()。这是 channel 等路径已经在用的规范入口
- **验证**: tests/coroutine/test_wait_intlist_typeerror.al（覆盖 waitAll([1,2])、waitAll([1])、waitAny([1])、混合列表、str 元素，全部应报 TypeError）
- **验收**: 待审计方回归
