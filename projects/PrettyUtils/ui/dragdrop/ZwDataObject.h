#pragma once

struct Win32DragDropParams
{
    void *pDataObj;            // IDataObject*
    unsigned long grfKeyState; // DWORD
    long long pt_x;
    long long pt_y;
    unsigned long *pdwEffect; // DWORD*
};
