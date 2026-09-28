# tofix_issue_94 — channelSelect 空 cases / 非法项永久停车

- **根因**: IntrinsicChannelSelect 对 casesList 无空校验；纯 int 列表（intMode）elements 为空使项校验循环零次执行，两者都落入"无就绪 case → 挂起轮询"路径（主协程挂死进程）
- **修复**: 入口 casesList->FlushIntElements() + 空 list 抛 TypeError（SPEC 13.12 明文）；项级校验（非 list / 缺 channel / 非法 kind）原本已存在，flush 后对 [42] / ["nope"] / 混合列表同样生效
- **验证**: tests/coroutine/test_select_empty_cases_typeerror.al（空 list / int 项 / str 项 / 混合列表全 TypeError；合法 select 超时与唤醒形态不回归）
- **验收**: 待蓝军回归
