// Copyright (c) 2012 The Chromium Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Defines all the "base" command-line switches.

#ifndef BASE_BASE_SWITCHES_H_
#define BASE_BASE_SWITCHES_H_

#include "build/build_config.h"
#include "base/base_export.h"
namespace switches {

BASE_EXPORT extern const char kDisableBestEffortTasks[];
BASE_EXPORT extern const char kDisableBreakpad[];
BASE_EXPORT extern const char kDisableFeatures[];
BASE_EXPORT extern const char kDisableLowEndDeviceMode[];
BASE_EXPORT extern const char kEnableCrashReporter[];
BASE_EXPORT extern const char kEnableFeatures[];
BASE_EXPORT extern const char kEnableLowEndDeviceMode[];
BASE_EXPORT extern const char kForceFieldTrials[];
BASE_EXPORT extern const char kFullMemoryCrashReport[];
BASE_EXPORT extern const char kLogBestEffortTasks[];
BASE_EXPORT extern const char kNoErrorDialogs[];
BASE_EXPORT extern const char kProfilingAtStart[];
BASE_EXPORT extern const char kProfilingFile[];
BASE_EXPORT extern const char kProfilingFlush[];
BASE_EXPORT extern const char kTestChildProcess[];
BASE_EXPORT extern const char kTestDoNotInitializeIcu[];
BASE_EXPORT extern const char kTraceToFile[];
BASE_EXPORT extern const char kTraceToFileName[];
BASE_EXPORT extern const char kV[];
BASE_EXPORT extern const char kVModule[];
BASE_EXPORT extern const char kWaitForDebugger[];

#if defined(OS_WIN)
extern const char kDisableHighResTimer[];
extern const char kDisableUsbKeyboardDetect[];
#endif

#if defined(OS_LINUX) && !defined(OS_CHROMEOS)
extern const char kDisableDevShmUsage[];
#endif

#if defined(OS_POSIX)
extern const char kEnableCrashReporterForTesting[];
#endif

#if defined(OS_ANDROID)
extern const char kEnableReachedCodeProfiler[];
extern const char kOrderfileMemoryOptimization[];
#endif

#if defined(OS_LINUX)
extern const char kEnableThreadInstructionCount[];
#endif

}  // namespace switches

#endif  // BASE_BASE_SWITCHES_H_
