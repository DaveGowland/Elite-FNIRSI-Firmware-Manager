// =====================================================
// Elite Automation Limited
// David Gowland
// 2026
// =====================================================
//
// File: Splash_Screen.cpp
// Description: Startup Picture, Also Used As The About Window
//
// Revision History:
// 2026-12-18 - Initial Version
//
// =====================================================

#include "Splash_Screen.h"

#include "Resource_IDs.h"

#include <algorithm>
#include <objbase.h>
#include <wincodec.h>
#include <wrl/client.h>

#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "windowscodecs.lib")

namespace Elite::Manager
{

namespace
{

using Microsoft::WRL::ComPtr;

constexpr wchar_t Splash_Class[] = L"EliteFNIRSIFirmwareManagerSplash";
constexpr UINT_PTR Close_Timer = 1;
constexpr COLORREF Version_Color = RGB(163, 181, 198);

/// <summary>The One Splash Window And The Picture It Shows</summary>
struct Splash_State
{
    HWND Window = nullptr;
    HBITMAP Picture = nullptr;
    SIZE Size{};
    std::wstring Version;
};

Splash_State Splash;

/// <summary>Reads The Built-In PNG. Returns Null If Windows Cannot Read It</summary>
HBITMAP Load_Picture(HINSTANCE Instance, SIZE& Size)
{
    const HRSRC Found = FindResourceW(Instance, MAKEINTRESOURCEW(SPLASH_PICTURE_ID), RT_RCDATA);
    const HGLOBAL Loaded = Found ? LoadResource(Instance, Found) : nullptr;
    auto* Bytes = Loaded ? static_cast<BYTE*>(LockResource(Loaded)) : nullptr;
    if (!Bytes)
    {
        return nullptr;
    }

    ComPtr<IWICImagingFactory> Factory;
    ComPtr<IWICStream> Stream;
    ComPtr<IWICBitmapDecoder> Decoder;
    ComPtr<IWICBitmapFrameDecode> Frame;
    ComPtr<IWICFormatConverter> Pixels;
    UINT Width = 0;
    UINT Height = 0;

    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&Factory))) ||
        FAILED(Factory->CreateStream(&Stream)) ||
        FAILED(Stream->InitializeFromMemory(Bytes, SizeofResource(Instance, Found))) ||
        FAILED(Factory->CreateDecoderFromStream(Stream.Get(), nullptr, WICDecodeMetadataCacheOnLoad, &Decoder)) ||
        FAILED(Decoder->GetFrame(0, &Frame)) || FAILED(Factory->CreateFormatConverter(&Pixels)) ||
        FAILED(Pixels->Initialize(Frame.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0.0,
                                  WICBitmapPaletteTypeCustom)) ||
        FAILED(Pixels->GetSize(&Width, &Height)) || Width == 0 || Height == 0 || Width > 4096 || Height > 4096)
    {
        return nullptr;
    }

    BITMAPINFO Format{};
    Format.bmiHeader.biSize = sizeof(Format.bmiHeader);
    Format.bmiHeader.biWidth = static_cast<LONG>(Width);
    Format.bmiHeader.biHeight = -static_cast<LONG>(Height);
    Format.bmiHeader.biPlanes = 1;
    Format.bmiHeader.biBitCount = 32;
    Format.bmiHeader.biCompression = BI_RGB;

    void* Memory = nullptr;
    const HBITMAP Picture = CreateDIBSection(nullptr, &Format, DIB_RGB_COLORS, &Memory, nullptr, 0);
    if (!Picture || FAILED(Pixels->CopyPixels(nullptr, Width * 4, Width * Height * 4, static_cast<BYTE*>(Memory))))
    {
        if (Picture)
        {
            DeleteObject(Picture);
        }

        return nullptr;
    }

    Size = {static_cast<LONG>(Width), static_cast<LONG>(Height)};
    return Picture;
}

/// <summary>Draws The Picture And The Version In Its Lower Right Corner</summary>
void Paint_Splash(HWND Window)
{
    PAINTSTRUCT Paint{};
    const HDC Screen = BeginPaint(Window, &Paint);
    const HDC Memory = CreateCompatibleDC(Screen);
    const HGDIOBJ Previous_Picture = SelectObject(Memory, Splash.Picture);
    const HFONT Font = CreateFontW(-14, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                                   CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, L"Segoe UI");

    BitBlt(Screen, 0, 0, Splash.Size.cx, Splash.Size.cy, Memory, 0, 0, SRCCOPY);
    const HGDIOBJ Previous_Font = SelectObject(Screen, Font);
    SetBkMode(Screen, TRANSPARENT);
    SetTextColor(Screen, Version_Color);
    RECT Area{0, Splash.Size.cy - 40, Splash.Size.cx - 36, Splash.Size.cy - 14};
    DrawTextW(Screen, Splash.Version.c_str(), -1, &Area, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

    SelectObject(Screen, Previous_Font);
    SelectObject(Memory, Previous_Picture);
    DeleteObject(Font);
    DeleteDC(Memory);
    EndPaint(Window, &Paint);
}

LRESULT CALLBACK Splash_Procedure(HWND Window, UINT Message, WPARAM W_Param, LPARAM L_Param)
{
    switch (Message)
    {
        case WM_PAINT:
            Paint_Splash(Window);
            return 0;

        case WM_ERASEBKGND:
            return 1;

        case WM_TIMER:
        case WM_LBUTTONDOWN:
        case WM_RBUTTONDOWN:
        case WM_KEYDOWN:
            DestroyWindow(Window);
            return 0;

        case WM_DESTROY:
            KillTimer(Window, Close_Timer);
            DeleteObject(Splash.Picture);
            Splash = {};
            return 0;

        default:
            return DefWindowProcW(Window, Message, W_Param, L_Param);
    }
}

/// <summary>Creates The Window Centered On The Owner, Or On The Screen Before The Owner Exists</summary>
bool Create_Splash(HINSTANCE Instance, HWND Owner, const std::wstring& Version)
{
    if (Splash.Window)
    {
        DestroyWindow(Splash.Window);
    }

    WNDCLASSEXW Type{};
    Type.cbSize = sizeof(Type);
    Type.lpfnWndProc = Splash_Procedure;
    Type.hInstance = Instance;
    Type.lpszClassName = Splash_Class;
    Type.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    Type.style = CS_DROPSHADOW;
    if (!RegisterClassExW(&Type) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
    {
        return false;
    }

    Splash.Picture = Load_Picture(Instance, Splash.Size);
    if (!Splash.Picture)
    {
        return false;
    }

    RECT Around{};
    if (!Owner || IsIconic(Owner) || !GetWindowRect(Owner, &Around))
    {
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &Around, 0);
    }

    Splash.Version = Version;
    const int Left = Around.left + (Around.right - Around.left - Splash.Size.cx) / 2;
    const int Top = Around.top + (Around.bottom - Around.top - Splash.Size.cy) / 2;
    Splash.Window = CreateWindowExW(WS_EX_TOOLWINDOW, Splash_Class, Version.c_str(), WS_POPUP, Left, std::max(0, Top),
                                    Splash.Size.cx, Splash.Size.cy, Owner, nullptr, Instance, nullptr);
    if (!Splash.Window)
    {
        DeleteObject(Splash.Picture);
        Splash = {};
        return false;
    }

    return true;
}

/// <summary>Shows The Picture. A Splash That Cannot Be Shown Never Stops The Program</summary>
void Show_Picture(HINSTANCE Instance, HWND Owner, const std::wstring& Version, UINT Milliseconds)
{
    const HRESULT Started = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const bool Created = Create_Splash(Instance, Owner, Version);
    if (SUCCEEDED(Started))
    {
        CoUninitialize();
    }

    if (!Created)
    {
        return;
    }

    if (Milliseconds > 0)
    {
        SetTimer(Splash.Window, Close_Timer, Milliseconds, nullptr);
    }

    ShowWindow(Splash.Window, SW_SHOW);
    UpdateWindow(Splash.Window);
}

} // namespace

void Show_Splash_Screen(HINSTANCE Instance, HWND Owner, const std::wstring& Version, UINT Milliseconds)
{
    Show_Picture(Instance, Owner, Version, Milliseconds);
}

void Show_About_Window(HINSTANCE Instance, HWND Owner, const std::wstring& Version)
{
    Show_Picture(Instance, Owner, Version, 0);
}

} // namespace Elite::Manager
