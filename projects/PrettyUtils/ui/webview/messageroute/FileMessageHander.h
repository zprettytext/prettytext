#pragma once
#include "BaseMessageHander.h"

class TauriBridge;

// JS <-> native file operations, counterpart of webapp/hybrid-sdk/src/file.ts.
// Text & binary read/write (binary transported as base64), create, delete, copy.
// Registered on the shared WebViewMessageRoute so every MsEdgeWebView2 window can
// serve the commands.
class FileMessageHander : public BaseRequestMessageHander
{
public:
  FileMessageHander();

  bool HanderJsCall(const JsCallInfo& callInfo) override;

  // Commands of the dir_* family that open a modal dialog have to reply from the
  // UI thread's own loop, so they are registered on the bridge's async path
  // rather than through the synchronous jsHanders_ map above. Called by
  // RegisterAppHandlers.
  static void RegisterAsyncHandlers(TauriBridge& bridge);

private:
  void OnJs2C_ReadFileText(const JsCallInfo& callInfo);
  void OnJs2C_ReadFileBinary(const JsCallInfo& callInfo);
  void OnJs2C_WriteFileText(const JsCallInfo& callInfo);
  void OnJs2C_WriteFileBinary(const JsCallInfo& callInfo);
  void OnJs2C_CreateFile(const JsCallInfo& callInfo);
  void OnJs2C_DeleteFile(const JsCallInfo& callInfo);
  void OnJs2C_CopyFile(const JsCallInfo& callInfo);
  void OnJs2C_StatFile(const JsCallInfo& callInfo);
  void OnJs2C_SelectFile(const JsCallInfo& callInfo);
  void OnJs2C_GetCommonDirectory(const JsCallInfo& callInfo);
  void OnJs2C_CreateDirectory(const JsCallInfo& callInfo);
  void OnJs2C_DirectoryExists(const JsCallInfo& callInfo);
  void OnJs2C_ListDirectory(const JsCallInfo& callInfo);
};
