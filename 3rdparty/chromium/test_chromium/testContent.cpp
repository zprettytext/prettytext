#include <base/logging.h>
#include <base/message_loop/message_loop.h>
#include <base/task/post_task.h>
#include "base/at_exit.h"
#include <base/task/thread_pool/thread_pool_instance.h>
#include "base/threading/thread_task_runner_handle.h"
#include "content/browser/browser_thread_impl.h"
#include "content/browser/scheduler/browser_task_executor.h"
#include <iostream>
#if 1
using namespace content;

void Hello()
{
    CHECK(BrowserThread::CurrentlyOn(BrowserThread::UI));
    std::cout << "UI task!\n";
}

void HelloPool ()
{
    CHECK(!BrowserThread::CurrentlyOn(BrowserThread::UI));
    std::cout << "Pool task!\n";

    base::PostTask(
        FROM_HERE, { BrowserThread::UI },
        base::BindOnce(&Hello));

}

void Hello3()
{
    CHECK(BrowserThread::CurrentlyOn(BrowserThread::UI));
    std::cout << "UI task!\n";
}


int main(int argc, char** argv)
{
    base::AtExitManager exit_manager;
    BrowserTaskExecutor::Create();

    std::unique_ptr<BrowserThreadImpl> main_thread_;
    main_thread_.reset(new BrowserThreadImpl(BrowserThread::UI, base::ThreadTaskRunnerHandle::Get()));


    base::ThreadPoolInstance::CreateAndStartWithDefaultParams("Demo");
    base::PostTask(FROM_HERE, base::BindOnce(&HelloPool));


    base::RunLoop run_loop;
    base::ThreadTaskRunnerHandle::Get()->PostTask(FROM_HERE,base::BindOnce(&Hello));


    /*class Ref : public base::RefCountedThreadSafe<Ref> {
    public:
        void Foo() {  }
    };
    scoped_refptr<Ref> ref = new Ref();*/

    base::ThreadTaskRunnerHandle::Get()->PostDelayedTask(FROM_HERE,base::BindOnce(run_loop.QuitClosure()), base::TimeDelta::FromSeconds(10));
    run_loop.Run();
    
    //base::ThreadPoolInstance::CreateAndStartWithDefaultParams("Demo");

    //base::ThreadPoolInstance::Create("process_name");
    //base::ThreadPoolInstance::Get()->Start(params);

    BrowserTaskExecutor::Shutdown();



    /* base::ThreadPool::PostTask(
    FROM_HERE, { base::TaskPriority::BEST_EFFORT, base::MayBlock() },
    base::BindOnce(&Hello));*/



    //scoped_refptr<base::TaskRunner> task_runner_ = base::ThreadPool::CreateTaskRunner({ base::TaskPriority::USER_VISIBLE});
    //task_runner_->PostTask(FROM_HERE, base::BindOnce(&Hello));

    // 不能使用以下方法创建任务，会导致程序崩溃，因为当前线程没有创建消息循环
    //base::MessageLoopCurrent::Get()->task_runner()->PostTask(FROM_HERE, base::BindOnce(&Hello));

    // 由于线程池默认不会阻塞程序运行，因此这里为了看到结果使用getchar()阻塞主线程。当前进程中共有4个线程，1个主线程，1个线程池Service线程，2个Worker线程。

    //base::ThreadTaskRunnerHandle::Get()->PostTask(FROM_HERE, base::BindOnce(&Hello));
    //getchar();
    //base::ThreadPoolInstance::Get()->Shutdown();
    return 0;
}
#endif