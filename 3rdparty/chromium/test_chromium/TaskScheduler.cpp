#include <base/logging.h>
#include <base/message_loop/message_loop.h>
#include <base/task/post_task.h>
#include <base/task/thread_pool/thread_pool_instance.h>
#include "base/threading/thread_task_runner_handle.h"

#include <iostream>
#if 0
void Hello()
{
    std::cout << "hello,demo!";
}


int main(int argc, char** argv)
{
    base::ThreadPoolInstance::CreateAndStartWithDefaultParams("Demo");

    //base::ThreadPoolInstance::Create("process_name");
    //base::ThreadPoolInstance::Get()->Start(params);

    base::PostTask(FROM_HERE, base::BindOnce(&Hello));



   /* base::ThreadPool::PostTask(
        FROM_HERE, { base::TaskPriority::BEST_EFFORT, base::MayBlock() },
        base::BindOnce(&Hello));*/



    //scoped_refptr<base::TaskRunner> task_runner_ = base::ThreadPool::CreateTaskRunner({ base::TaskPriority::USER_VISIBLE});
    //task_runner_->PostTask(FROM_HERE, base::BindOnce(&Hello));

    // 不能使用以下方法创建任务，会导致程序崩溃，因为当前线程没有创建消息循环
    //base::MessageLoopCurrent::Get()->task_runner()->PostTask(FROM_HERE, base::BindOnce(&Hello));

    // 由于线程池默认不会阻塞程序运行，因此这里为了看到结果使用getchar()阻塞主线程。当前进程中共有4个线程，1个主线程，1个线程池Service线程，2个Worker线程。

    //base::ThreadTaskRunnerHandle::Get()->PostTask(FROM_HERE, base::BindOnce(&Hello));
    getchar();
    base::ThreadPoolInstance::Get()->Shutdown();
    return 0;
}
#endif