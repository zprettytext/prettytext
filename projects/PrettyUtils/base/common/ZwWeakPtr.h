#pragma once
#include "thirdparty/chromebase.h"
class ZwWeakPtr
{
public:
    base::WeakPtr<bool> GetWeakPtr()
    {
        return factory.GetWeakPtr();
    }

    void Cancel()
    {
        factory.InvalidateWeakPtrs();
    }

private:
    base::WeakPtrFactory<bool> factory{ &_flag };
    bool _flag = false;
};