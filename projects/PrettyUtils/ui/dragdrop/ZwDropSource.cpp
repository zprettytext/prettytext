#include "stdafx.h"
#include "ZwDropSource.h"
 
HANDLE StringToHandle(char *szText, int nTextLen)
{
    void  *ptr;
 
    // if text length is -1 then treat as a nul-terminated string
    if(nTextLen == -1)
        nTextLen = (int)strlen(szText) + 1;
 
    // allocate and lock a global memory buffer. Make it fixed
    // data so we don't have to use GlobalLock
    ptr = (void *)GlobalAlloc(GMEM_FIXED, nTextLen);
 
    // copy the string into the buffer
    memcpy(ptr, szText, nTextLen);
 
    return ptr;
}
 
//
//  Constructor
//
ZwDropSource::ZwDropSource()
{
    m_lRefCount = 1;
}
 
//
//  Destructor
//
ZwDropSource::~ZwDropSource()
{
}
 
//
//  IUnknown::AddRef
//
ULONG __stdcall ZwDropSource::AddRef(void)
{
    // increment object reference count
    return InterlockedIncrement(&m_lRefCount);
}
 
//
//  IUnknown::Release
//
ULONG __stdcall ZwDropSource::Release(void)
{
    // decrement object reference count
    LONG count = InterlockedDecrement(&m_lRefCount);
         
    if(count == 0)
    {
        delete this;
        return 0;
    }
    else
    {
        return count;
    }
}
 
//
//  IUnknown::QueryInterface
//
HRESULT __stdcall ZwDropSource::QueryInterface(REFIID iid, void **ppvObject)
{
    // check to see what interface has been requested
    if(iid == IID_IDropSource || iid == IID_IUnknown)
    {
        AddRef();
        *ppvObject = this;
        return S_OK;
    }
    else
    {
        *ppvObject = 0;
        return E_NOINTERFACE;
    }
}
 
//
//  ZwDropSource::QueryContinueDrag
//
//  Called by OLE whenever Escape/Control/Shift/Mouse buttons have changed
//
HRESULT __stdcall ZwDropSource::QueryContinueDrag(BOOL fEscapePressed, DWORD grfKeyState)
{
    // if the <Escape> key has been pressed since the last call, cancel the drop
    if(fEscapePressed == TRUE)
        return DRAGDROP_S_CANCEL;  
 
    // if the <LeftMouse> button has been released, then do the drop!
    if((grfKeyState & MK_LBUTTON) == 0)
        return DRAGDROP_S_DROP;
 
   
    _binderQueryContinueDrag.callfun(fEscapePressed,grfKeyState);
    return S_OK;
}
 
//
//  ZwDropSource::GiveFeedback
//
//  Return either S_OK, or DRAGDROP_S_USEDEFAULTCURSORS to instruct OLE to use the
//  default mouse cursor images
//
HRESULT __stdcall ZwDropSource::GiveFeedback(DWORD dwEffect)
{
    return DRAGDROP_S_USEDEFAULTCURSORS;
}
 
//
//  Helper routine to create an IDropSource object
// 
HRESULT CreateDropSource(IDropSource **ppDropSource)
{
    if(ppDropSource == 0)
        return E_INVALIDARG;
 
    *ppDropSource = new ZwDropSource();
 
    return (*ppDropSource) ? S_OK : E_OUTOFMEMORY;
 
}