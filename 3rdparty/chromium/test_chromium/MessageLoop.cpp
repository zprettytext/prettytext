#include "base/logging.h"
#include "base/message_loop/message_loop.h"
#include "base/message_loop/message_loop_current.h"
#include "base/task/post_task.h"
#include "base/task/single_thread_task_executor.h"
#include "base/task/thread_pool/thread_pool_impl.h"
#include "base/task/thread_pool/thread_pool_instance.h"
#include "base/threading/thread_task_runner_handle.h"
#include "base/timer/timer.h"
#include <iostream>

#if 0
void Hello() {
    std::cout << "hello,demo!\n";
}

int main(int argc, char** argv) {
    // 创建消息循环
    base::MessageLoop message_loop;
    // 也可以使用下面的方法。它们的区别仅在于 MessageLoop 对外暴露了更多的内部接口。
    // 在当前线程创建一个可执行 task 的环境，同样需要使用 RunLoop 启动
    // base::SingleThreadTaskExecutor main_task_executer;

    base::RunLoop run_loop;
    // 使用 message_loop 对象直接创建任务

    message_loop.task_runner()->PostTask(FROM_HERE, base::BindOnce(&Hello));
    // 获取当前线程的 task runner
    base::ThreadTaskRunnerHandle::Get()->PostTask(FROM_HERE,base::BindOnce(&Hello));

    // run_loop.QuitClosure() 作用是做了一个闭包
    message_loop.task_runner()->PostDelayedTask(FROM_HERE, run_loop.QuitClosure(), base::TimeDelta::FromSeconds(10));
    run_loop.Run();

    return 0;
}
#endif