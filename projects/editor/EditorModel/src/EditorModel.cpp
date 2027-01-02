#include "stdafx.h"
namespace editor_model
{
  void Init()
  {
    static BOOL isInited = FALSE;
    if (!isInited) {
      init_fast_ascii_op();
      isInited = TRUE;
    }
  }

  void UnInit()
  {
  }
}
