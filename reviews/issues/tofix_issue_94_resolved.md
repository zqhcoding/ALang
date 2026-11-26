# tofix_issue_94 — channelSelect 传入空 cases 或非法项时永久挂起

- **根因**: IntrinsicChannelSelect 对 casesList 没有空校验。纯 int 列表（intMode）的 elements 为空，项校验循环执行零次。这两种输入都会走到"没有就绪 case 就挂起轮询"的路径，结果是主协程挂死，进程不退出
- **修复**: 入口处调用 casesList->FlushIntElements()，空 list 抛 TypeError，与 SPEC 13.12 的明文一致。项级校验（非 list、缺 channel、非法 kind）本来就存在，flush 之后对 [42]、["nope"] 和混合列表同样生效
- **验证**: tests/coroutine/test_select_empty_cases_typeerror.al 覆盖空 list、int 项、str 项和混合列表，四种都抛 TypeError；合法的 select 在超时与唤醒两种形态下没有回归
- **验收**: 待蓝军回归
