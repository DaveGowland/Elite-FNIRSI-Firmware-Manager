// =====================================================
// Elite Automation Limited
// David Gowland
// 2026
// =====================================================
//
// File: Splash_Screen.h
// Description: Startup Picture, Also Used As The About Window
//
// Revision History:
// 2026-12-18 - Initial Version
//
// =====================================================

#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <string>

namespace Elite::Manager
{

/// <summary>Shows The Startup Picture Until A Time Limit, A Click Or A Key. Returns At Once</summary>
void Show_Splash_Screen(HINSTANCE Instance, HWND Owner, const std::wstring& Version, UINT Milliseconds);

/// <summary>Shows The Same Picture As An About Window Until A Click Or A Key</summary>
void Show_About_Window(HINSTANCE Instance, HWND Owner, const std::wstring& Version);

} // namespace Elite::Manager
