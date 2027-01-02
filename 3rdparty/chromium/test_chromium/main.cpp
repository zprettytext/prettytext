#include "base/command_line.h"
#include "base/files/file_path.h"
#include "base/compiler_specific.h"
#include "base/logging.h"

#include "base/at_exit.h"
#include "base/bind.h"

#include "base/logging.h"
#include "base/command_line.h"


#include "base/bind_helpers.h"
#include "base/callback.h"
#include "base/strings/string_number_conversions.h" // for base::StringToInt
#include "base/single_thread_task_runner.h"


#include "base/message_loop/message_loop.h"
#include "base/run_loop.h"

using namespace base;

void exit_first(void* data) { LOG(INFO) << "first"; }
void exit_last(void* data)  { LOG(INFO) << "second"; }
void exit_task(void* data)  { LOG(INFO) << "use bind"; }

class task {
public:
  task()
  {
    void* pp = new int;
  }
  void func() { 

    LOG(INFO) << sssss; 
  }
private:
  std::string sssss = "1234";
};



void test_message_loop()
{
  base::AtExitManager exit_manager; // must have this, else assert
  const char* psz_second_to_sleep = "3";
  int duration_seconds = 0;

  if (!base::StringToInt(psz_second_to_sleep, &duration_seconds) ||
    duration_seconds < 0) {
    printf("time convert failed\n");
    return;
  }

  base::TimeDelta duration = base::TimeDelta::FromSeconds(duration_seconds);
  base::MessageLoop main_loop;
  base::RunLoop run_loop;

  // run_loop.QuitClosure() 作用是做了一个闭包
  main_loop.task_runner()->PostDelayedTask(FROM_HERE, run_loop.QuitClosure(), duration);
  run_loop.Run();

  printf("test_message_loop end\n");
  // 效果 - psz_second_to_sleep 秒后退出
}



void test_task(); 
int main(int argc, char** argv) {

    //test_task();

    base::AtExitManager manager; //这个对象在析构的时候，会去回调注册的callback
    task tsk;
    base::AtExitManager::RegisterCallback(&exit_first, nullptr);   //注册callback
    base::AtExitManager::RegisterCallback(&exit_last, nullptr);
    //指出注册base::Bind绑定的callback
    base::AtExitManager::RegisterTask(base::BindOnce(&exit_task, nullptr));
    base::AtExitManager::RegisterTask(base::Bind(&task::func, base::Unretained(&tsk)));

    test_message_loop();


    CHECK(CommandLine::Init(argc, argv));
    CommandLine::Init(argc, argv);
    CommandLine* command_line = CommandLine::ForCurrentProcess();
    std::string greeting = command_line->GetSwitchValueASCII("greeting");
    std::string name = command_line->GetSwitchValueASCII("name");
    if (greeting.empty())
        greeting = "Hello";
    if (name.empty())
        name = "World";

    LOG(INFO) << greeting << ", " << name;

    base::FilePath program = command_line->GetProgram();
    LOG(INFO) << program.value();
    LOG(INFO) << command_line->GetCommandLineString();
    LOG(INFO) << command_line->GetArgumentsString();
}