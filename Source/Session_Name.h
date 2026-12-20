// =====================================================
// Elite Automation Limited
// David Gowland
// 2026
// =====================================================
//
// File: Session_Name.h
// Description: Names And Recognizes Diagnostic Session Folders And ZIP Files
//
// Revision History:
// 2026-12-18 - Initial Version
//
// =====================================================

#pragma once

#include <string>
#include <string_view>

namespace Elite::Session_Names
{

/// <summary>Builds A Date-First Session Name, Such As 2026-12-18_20-31-05-752 - Guided Check</summary>
std::wstring Make_Session_Name(std::wstring_view Time_Stamp, std::wstring_view Description);

/// <summary>Returns True For A Session Of This Description In The Present Or The Older FNIRSI_ Name Style</summary>
bool Is_Session_Name(std::wstring_view Name, std::wstring_view Description);

} // namespace Elite::Session_Names
