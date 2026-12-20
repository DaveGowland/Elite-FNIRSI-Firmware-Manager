// Elite FNIRSI Firmware Manager | Qualified_Meter.h
// A Made-Up Meter, Only For The Tests

#pragma once

namespace Elite::Guided
{
// Experimental Full Scope Qualification Is Limited To The Previously Verified Development Meter
inline constexpr bool Has_Qualified_Meter = true;
inline constexpr wchar_t Full_Scope_Serial[] = L"C0FFEE123456";
inline constexpr wchar_t Full_Scope_Calibration_SHA[] =
    L"0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
} // namespace Elite::Guided
