#include <stdlib.h>
#include <stdio.h>

#include <string>

#include "base/logging.h"
#include "base/command_line.h"

#include "base/bind.h"
#include "base/bind_helpers.h"
#include "base/callback.h"
#include "base/strings/string_number_conversions.h" // for base::StringToInt

#include "base/at_exit.h" // for base::AtExitManager
#include "base/message_loop/message_loop.h"
#include "base/run_loop.h"

#include "base/task_runner.h"
#include "base/threading/thread.h"
#include "base/threading/platform_thread.h"

using namespace base;
namespace {
    bool FindNonTrivialFactor(int n, int* factor)
    {
        // Really naive algorithm.
        for (int i = 2; i < n; ++i) {
            PlatformThread::Sleep(TimeDelta::FromMilliseconds(1000));

            if (n % i == 0) {
                *factor = i;
                return true;
            }
        }

        return false;
    }

    void FindNonTrivialFactorHelper(int n, int* factor, bool* found)
    {
        *found = FindNonTrivialFactor(n, factor);
    }

    void PrintStatusUpdate(base::Time start_time)
    {
        double num_seconds = (base::Time::Now() - start_time).InSecondsF();
        printf("Waited for %f seconds...\n", num_seconds);
    }

    void PrintStatusUpdateRepeatedly(
        const scoped_refptr<base::TaskRunner>& task_runner,
        base::Time start_time,
        base::TimeDelta print_interval)
    {
        PrintStatusUpdate(start_time);

        task_runner->PostDelayedTask(
            FROM_HERE,
            base::Bind(
                PrintStatusUpdateRepeatedly,
                task_runner,
                start_time,
                print_interval),
            print_interval);
    }
} // namespace

void test_task()
{
    base::AtExitManager exit_manager;
    const char* psz_prime = "3838703";

    int n = 0;
    if (!base::StringToInt(psz_prime, &n) || n < 2) {
        printf("invalid n `%s'\n", psz_prime);
        return;
    }

    base::Thread worker_thread("Worker thread");
    CHECK(worker_thread.Start());

    base::MessageLoop main_loop;
    base::RunLoop run_loop;
    int factor = 0;
    bool found = false;

    worker_thread.task_runner()->PostTaskAndReply(
        FROM_HERE,
        base::Bind(&FindNonTrivialFactorHelper, n, &factor, &found),
        run_loop.QuitClosure());

    PrintStatusUpdateRepeatedly(
        main_loop.task_runner(),
        base::Time::Now(),
        base::TimeDelta::FromSeconds(1));

    run_loop.Run();
    worker_thread.Stop();

    if (found) {
        printf("found non-trivial factor %d for %d\n", factor, n);
        DCHECK_EQ(n % factor, 0);
    }
    else {
        printf("%d is prime\n", n);
    }
}
