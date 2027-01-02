#include "pch.h"
#include <UIAutomation.h>


#pragma comment(lib, "uiautomationcore.lib")

BOOL CALLBACK EnumWindowsProc(HWND hwnd, LPARAM lParam)
{
  wchar_t className[256];
  GetClassNameW(hwnd, className, 256);

  if (wcscmp(className, L"CabinetWClass") == 0) {
    std::wcout << L"Found Explorer Window: " << hwnd << std::endl;

    CComPtr<IUIAutomation> spAutomation;
    if (FAILED(CoCreateInstance(CLSID_CUIAutomation, NULL, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&spAutomation)))) {
      return TRUE;
    }

    CComPtr<IUIAutomationElement> spRoot;
    if (FAILED(spAutomation->ElementFromHandle(hwnd, &spRoot))) {
      return TRUE;
    }

    CComPtr<IUIAutomationCondition> spTabCondition;
    spAutomation->CreatePropertyCondition(UIA_ControlTypePropertyId, CComVariant(UIA_TabControlTypeId),&spTabCondition);

    CComPtr<IUIAutomationElement> spTab;
    spRoot->FindFirst(TreeScope_Subtree, spTabCondition, &spTab);

    if (!spTab) {
      std::wcout << L"No Tab control found in this window." << std::endl;
      return TRUE;
    }

    CComPtr<IUIAutomationCondition> spTabItemCondition;
    spAutomation->CreatePropertyCondition(UIA_ControlTypePropertyId, CComVariant(UIA_TabItemControlTypeId),
      &spTabItemCondition);

    CComPtr<IUIAutomationElementArray> spTabItems;
    spTab->FindAll(TreeScope_Children, spTabItemCondition, &spTabItems);

    if (!spTabItems)
      return TRUE;

    int count = 0;
    spTabItems->get_Length(&count);

    for (int i = 0; i < count; i++) {
      CComPtr<IUIAutomationElement> spTabItem;
      spTabItems->GetElement(i, &spTabItem);

      if (spTabItem) {
        CComBSTR bstrName;
        spTabItem->get_CurrentName(&bstrName);
        if (bstrName.Length() > 0) {
          std::wcout << L"  Tab: " << bstrName << std::endl;
        }
      }
    }

    CComPtr<IUIAutomationCondition> spEditCondition;
    spAutomation->CreatePropertyCondition(UIA_ControlTypePropertyId, CComVariant(UIA_EditControlTypeId),
      &spEditCondition);

    CComPtr<IUIAutomationElement> spEdit;
    spRoot->FindFirst(TreeScope_Subtree, spEditCondition, &spEdit);

    if (spEdit) {
      CComVariant varValue;
      spEdit->GetCurrentPropertyValue(UIA_ValueValuePropertyId, &varValue);

      if (varValue.vt == VT_BSTR) {
        std::wcout << L"  Active Tab Full Path: " << varValue.bstrVal << std::endl;
      }
    }
  }
  return TRUE;
}


void TraverseTree(IUIAutomationTreeWalker *pTreeWalker, IUIAutomationElement *pElement, int depth = 0)
{
  if (!pTreeWalker || !pElement)
    return;

  CComBSTR bstrName, bstrClass;
  pElement->get_CurrentName(&bstrName);
  pElement->get_CurrentClassName(&bstrClass);

  for (int i = 0; i < depth; ++i)
  {
    printf("  ");
  }
    
  
  printf("[- %ls - ] Class=%ls\n", bstrName ? bstrName.m_str : L"(No Name)",bstrClass ? bstrClass.m_str : L"(No Class)");

  CComPtr<IUIAutomationElement> spChild;
  HRESULT hr = pTreeWalker->GetFirstChildElement(pElement, &spChild);
  if (SUCCEEDED(hr) && spChild) {
    while (spChild) {
      TraverseTree(pTreeWalker, spChild, depth + 1);

      CComPtr<IUIAutomationElement> spNext;
      hr      = pTreeWalker->GetNextSiblingElement(spChild, &spNext);
      spChild = spNext;
    }
  }
}

TEST(DISABLED_TestExplorer1, TestExplorer) {
  CComPtr<IUIAutomation> pAutomation;
  HRESULT hr = CoCreateInstance(CLSID_CUIAutomation8, NULL, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&pAutomation));

  if (FAILED(hr) || !pAutomation) {
    std::cout << "Failed to create UIAutomation instance" << std::endl;
    return;
  }

  CComPtr<IUIAutomationElement> pRoot;
  pAutomation->GetRootElement(&pRoot);

  CComPtr<IUIAutomationCondition> pCondition;
  pAutomation->CreatePropertyCondition(UIA_ClassNamePropertyId, CComVariant(L"CabinetWClass"), &pCondition);

  CComPtr<IUIAutomationElementArray> explorerWins;
  pRoot->FindAll(TreeScope_Children, pCondition, &explorerWins);

  int count = 0;
  explorerWins->get_Length(&count);
  std::cout << "\n>>> Found " << count << " Explorer windows" << std::endl;

  for (int i = 0; i < count; i++) {
    CComPtr<IUIAutomationElement> win;
    auto hr  = explorerWins->GetElement(i, &win);

    CComPtr<IUIAutomationElement9> win8;
    hr = win->QueryInterface(IID_PPV_ARGS(&win8));

    // 1. RawViewCondition
    CComPtr<IUIAutomationCondition> spCondition;
    pAutomation->get_RawViewCondition(&spCondition);

    // 2. 创建 TreeWalker
    CComPtr<IUIAutomationTreeWalker> spTreeWalker;
    pAutomation->CreateTreeWalker(spCondition, &spTreeWalker);


    TraverseTree(spTreeWalker, win, 0);

    //CComBSTR cachedName;
    //hr  = win->get_CurrentName(&cachedName);

    //if (SUCCEEDED(hr) && cachedName.m_str) {
    //  std::wstring name(cachedName.m_str); // 直接赋值
    //  wprintf(L"Cached Name: %s\n", name.c_str());
    //}

    CComPtr<IUIAutomationCondition> cbreadcrumbBar;
    pAutomation->CreatePropertyConditionEx(UIA_ClassNamePropertyId, CComVariant(L"LandmarkTarget"), PropertyConditionFlags_IgnoreCase,
      &cbreadcrumbBar);

    CComPtr<IUIAutomationElement> breadcrumbBar;
    win8->FindFirst(TreeScope_Subtree, cbreadcrumbBar, &breadcrumbBar);


    CComPtr<IUIAutomationCondition> cbreadcrumbBar1;
    pAutomation->CreatePropertyConditionEx(UIA_ClassNamePropertyId,
      CComVariant(L"FileExplorerExtensions.BreadcrumbBarItemControl"), PropertyConditionFlags_IgnoreCase ,&cbreadcrumbBar1);

    //CComPtr<IUIAutomationElementArray> breadcrumbBar1;
    //breadcrumbBar->FindAll(TreeScope_Children, cbreadcrumbBar1, &breadcrumbBar1);

    // 
   
    //if (breadcrumbBar1)
    //{
    //  int count = 0;
    //  breadcrumbBar1->get_Length(&count);
    //  std::cout << "\n>>> breadcrumbBar Found " << count << std::endl;

    // /* CComPtr<IUIAutomationCondition> texts;
    //  pAutomation->CreatePropertyCondition(UIA_ControlTypePropertyId, CComVariant(L"Text"),
    //    &breadcrumbBar);*/
    //}

  /*  CComPtr<IUIAutomationElement> pAddressBar;
    hr = pWindow->FindFirst(TreeScope_Subtree, pEditCondition, &pAddressBar);

    if (SUCCEEDED(hr) && pAddressBar) {
      CComBSTR name;
      if (SUCCEEDED(pAddressBar->get_CurrentName(&name)) && name.Length() > 0) {
        std::wcout << L"Window " << i << L" Path: " << name.m_str << std::endl;
      }
    }*/
  }
}