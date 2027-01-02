// Copyright 2018 The Chromium Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
#ifndef CHROME_BASE_LITE
#include "base/trace_event/builtin_categories.h"

namespace base {
namespace trace_event {

constexpr const char* BuiltinCategories::kBuiltinCategories[];
constexpr const char* BuiltinCategories::kCategoriesForTesting[];

}  // namespace trace_event
}  // namespace base
#endif  // CHROME_BASE_LITE