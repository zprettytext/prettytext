//
//  DROPSOURCE.H
//
//  Implementation of the IDropSource COM interface
//
//  By J Brown 2004
//
//  www.catch22.net
//
 
#pragma once
#include <Ole2.h>


PRETTYTEXT_CLASS HANDLE StringToHandle(char *szText, int nTextLen);
PRETTYTEXT_CLASS HRESULT CreateDropSource(IDropSource **ppDropSource);
 
class PRETTYTEXT_CLASS ZwDropSource : public IDropSource
{
public:
    //
    // IUnknown members
    //
    HRESULT __stdcall QueryInterface    (REFIID iid, void ** ppvObject);
    ULONG   __stdcall AddRef            (void);
    ULONG   __stdcall Release           (void);
 
    //
    // IDropSource members
    //
    HRESULT __stdcall QueryContinueDrag (BOOL fEscapePressed, DWORD grfKeyState);
    HRESULT __stdcall GiveFeedback      (DWORD dwEffect);
 
    //
    // Constructor / Destructor
    //
    ZwDropSource();
    virtual ~ZwDropSource();
public:
   zwbind2<int,BOOL,DWORD> _binderQueryContinueDrag;
private:
 
    //
    // private members and functions
    //
    LONG       m_lRefCount;
};