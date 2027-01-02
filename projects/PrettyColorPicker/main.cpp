#include <windows.h>
#include "ColorPickerApp.h"

// Program entry point
int APIENTRY wWinMain(
    _In_ HINSTANCE hInstance,
    _In_opt_ HINSTANCE hPrevInstance,
    _In_ LPWSTR lpCmdLine,
    _In_ int nCmdShow)
{
    UNREFERENCED_PARAMETER(hPrevInstance);
    UNREFERENCED_PARAMETER(lpCmdLine);
    UNREFERENCED_PARAMETER(nCmdShow);

    // Single-instance mutex
    HANDLE hMutex = CreateMutexW(nullptr, TRUE, L"Global\\PrettyColorPicker_SingleInstance");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        CloseHandle(hMutex);
        return -1;
    }

    // Per-monitor DPI awareness (V2) so that the window receives WM_DPICHANGED
    // when moving between monitors with different DPI scales.
    // This ensures pixel-accurate screen capture and rendering.
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    // Initialize COM
    HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    if (FAILED(hr)) {
        CloseHandle(hMutex);
        return -1;
    }

    int result = 0;
    {
        // Create and initialize application
        ColorPickerApp app;
        if (app.Initialize(hInstance)) {
            // Run message loop
            result = app.Run();
        } else {
            MessageBoxW(nullptr, L"Failed to initialize application", L"Error", MB_OK | MB_ICONERROR);
            result = -1;
        }
    }

    // Uninitialize COM
    CoUninitialize();
    CloseHandle(hMutex);

    return result;
}
