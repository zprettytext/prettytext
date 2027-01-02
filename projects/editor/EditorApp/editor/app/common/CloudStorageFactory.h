#pragma once

#include "CloundBase.h"

namespace editor_app {

  // Local notebook data root for the active backend:
  //   <appdata>\notebook\<configName>_<bucket>
  // where <configName> is the backend type selected by "cloud.active" ("r2" or
  // "oss"). The config sub-directory is local-only; cloud object keys stay
  // relative to the bucket.
  std::wstring GetNotebookRootPath(bool create = false);

  // Folder name of the active backend under `notebook`, e.g. "r2_prettytext".
  std::string GetNotebookConfigDirName();

  // Creates the configured object storage backend:
  //   "oss" -> Aliyun OSS dialect, "r2" -> AWS SigV4 (R2/S3).
  // The settings are read from "cloud.<configName>".
  std::unique_ptr<ICloudObjectStorage> CreateCloudStorage();

}  // namespace editor_app
