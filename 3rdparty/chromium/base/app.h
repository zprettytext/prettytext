// Copyright (c) 2012 The Chromium Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef BASE_APP_H_
#define BASE_APP_H_

#include <stdint.h>

#include <iosfwd>
#include <string>
#include <vector>
#include <atomic>
#pragma warning(push)
#pragma warning(disable : 4251)
#include "base/logging.h"
#include "base/message_loop/message_loop.h"
#include "base/message_loop/message_loop_current.h"
#include "base/task/post_task.h"
#include "base/task/single_thread_task_executor.h"
#include "base/task/thread_pool/thread_pool_impl.h"
#include "base/task/thread_pool/thread_pool_instance.h"
#include "base/threading/thread_task_runner_handle.h"
#include "base/at_exit.h"
#include "base/observer_list.h"
#include "content/browser/browser_thread_impl.h"
#include "content/browser/scheduler/browser_task_executor.h"

namespace base {
  class BASE_EXPORT AppObserver {
  public:
    virtual void OnIdle() = 0;
  protected:
    virtual ~AppObserver() = default;
  };

  //template struct BASE_EXPORT std::atomic<bool>;
  template class BASE_EXPORT std::unique_ptr<RunLoop>;
  template class BASE_EXPORT std::unique_ptr<content::BrowserThreadImpl>;
  template class BASE_EXPORT ObserverList<AppObserver>::Unchecked;
  class BASE_EXPORT App {
  public:
    static  std::atomic<bool>exitApp;
    static void CreateInstance();
    static App* GetInstance();
    App();
    ~App();
   
   /* void PostTaskToBackendThread(std::function<void(void)> closure);
    void PostTaskToUIThread(std::function<void(void)> closure);
    void PostDelayTaskToUIThread(std::function<void(void)> closure, int milliseconds);*/
    void RegisterQuitRouting(OnceClosure closure);
    //void RunTask(std::function<void(void)> closure);
    static void QuitApp();
    static void SetQuit() { exitApp = true; }
    void Run();
    void RunUntilIdle();
    void Shutdown();
    void AddObserver(AppObserver* obs) {
      observer_list_.AddObserver(obs);
    }

    void RemoveObserver(AppObserver* obs) {
      observer_list_.RemoveObserver(obs);
    }
    
    void NotifyIdle();
  private:
    void Quit();
    
    std::unique_ptr <RunLoop> run_loop;
    AtExitManager exit_manager;
    std::unique_ptr<content::BrowserThreadImpl> main_thread_;
    ObserverList<AppObserver>::Unchecked    observer_list_;
    std::vector<std::function<void(void)>> quitRoutings_;
    static OnceClosure quitClosure;
  };

#pragma warning(pop)
}  

#endif  // BASE_APP_H_
