// Copyright (c) 2012 The Chromium Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/app.h"
namespace base {
  std::atomic<bool> App::exitApp(false);
  base::OnceClosure App::quitClosure;
  std::unique_ptr<App> appInstance;
  void App::CreateInstance()
  {
    appInstance = std::make_unique<App>();
  }
  App *App::GetInstance()
  {
    return appInstance.get();
  }
  int Floor(float f)
  {
    return (int)std::floor(f);
  }
  App::App()
  {
    content::BrowserTaskExecutor::Create();
    main_thread_.reset(new content::BrowserThreadImpl(content::BrowserThread::UI, base::ThreadTaskRunnerHandle::Get()));
    base::ThreadPoolInstance::CreateAndStartWithDefaultParams("app");
    run_loop.reset(new RunLoop);
    quitClosure = base::BindOnce(&base::App::Quit, base::Unretained(this));
    
    //base::PostTask(FROM_HERE, base::BindRepeating(&Floor));
  }
   
  App::~App()
  {
    //content::BrowserTaskExecutor::Shutdown();
  }

 //void App::RunTask(std::function<void(void)> closure)
 // {
 //   closure();
 // }

 /* void App::PostTaskToBackendThread(std::function<void(void)> closure)
  {
    base::PostTask(
      FROM_HERE, base::BindOnce(&App::RunTask, base::Unretained(this), std::move(closure)));
  }*/

  /*void App::PostTaskToUIThread(std::function<void(void)> closure) 
  {
    base::PostTask(FROM_HERE, {content::BrowserThread::UI},base::BindOnce(&App::RunTask, base::Unretained(this),std::move(closure)));
  }*/

  void App::RegisterQuitRouting(OnceClosure closure)
  {
    exit_manager.RegisterTask(std::move(closure));
  }

 /* void App::PostDelayTaskToUIThread(std::function<void(void)> closure,int milliseconds)
  {
    base::PostDelayedTask(FROM_HERE, {content::BrowserThread::UI},
      base::BindOnce(&App::RunTask, base::Unretained(this),std::move(closure)), base::TimeDelta::FromMicroseconds(milliseconds));
  }*/

  void App::QuitApp()
  {
    exitApp = true;
    
    if (quitClosure)
    {
      std::move(quitClosure).Run();
    }
    else
    {
      AtExitManager::ProcessCallbacksNow();
    }
  }

  void App::NotifyIdle() {
    for (auto& observer : observer_list_)
      observer.OnIdle();
  }

  void App::Run()
  {
    run_loop->Run();
  }

  void App::RunUntilIdle()
  {
    NotifyIdle();
    run_loop->RunUntilIdle();
  }

  void App::Quit()
  {
    run_loop->QuitWhenIdle();
    AtExitManager::ProcessCallbacksNow();
  }

  void App::Shutdown()
  {
    content::BrowserTaskExecutor::Shutdown();
  }
}
