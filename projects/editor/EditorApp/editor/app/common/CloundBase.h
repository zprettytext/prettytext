#pragma once

// The object storage abstraction now lives in PrettyUtils so non-editor apps can
// reuse it. This header keeps the historical editor_app names working.
#include "PrettyUtils/base/io/CloudStorage.h"

namespace editor_app {
  using PrettyUtil::CloudFile;
  using PrettyUtil::ICloudObjectStorage;
}
