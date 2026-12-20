// =====================================================
// Elite Automation Limited
// David Gowland
// 2026
// =====================================================
//
// File: Session_Name.cpp
// Description: Names And Recognizes Diagnostic Session Folders And ZIP Files
//
// Revision History:
// 2026-12-18 - Initial Version
//
// =====================================================

#include "Session_Name.h"

#include <algorithm>

namespace Elite::Session_Names
{
namespace
{

// A Digit Is Shown As 0; Every Other Character Must Match Exactly
constexpr std::wstring_view Time_Stamp_Pattern = L"0000-00-00_00-00-00-000";
constexpr std::wstring_view Separator = L" - ";

bool Starts_With(std::wstring_view Text, std::wstring_view Beginning)
{
    return Text.substr(0, Beginning.size()) == Beginning;
}

bool Is_Time_Stamp(std::wstring_view Text)
{
    if (Text.size() != Time_Stamp_Pattern.size())
    {
        return false;
    }

    for (std::size_t Index = 0; Index < Text.size(); ++Index)
    {
        const bool Is_Digit = Text[Index] >= L'0' && Text[Index] <= L'9';

        if (Time_Stamp_Pattern[Index] == L'0' ? !Is_Digit : Text[Index] != Time_Stamp_Pattern[Index])
        {
            return false;
        }
    }

    return true;
}

} // namespace

std::wstring Make_Session_Name(std::wstring_view Time_Stamp, std::wstring_view Description)
{
    return std::wstring(Time_Stamp) + std::wstring(Separator) + std::wstring(Description);
}

bool Is_Session_Name(std::wstring_view Name, std::wstring_view Description)
{
    // Names Written By V1.0.0.12 And Earlier: FNIRSI_Guided_Check_<Time Stamp>
    std::wstring Older_Beginning = L"FNIRSI_" + std::wstring(Description) + L"_";
    std::replace(Older_Beginning.begin(), Older_Beginning.end(), L' ', L'_');

    if (Starts_With(Name, Older_Beginning))
    {
        return true;
    }

    // Present Names: <Time Stamp> - Guided Check, Optionally Followed By A Serial, Export Number Or Extension
    if (!Is_Time_Stamp(Name.substr(0, Time_Stamp_Pattern.size())))
    {
        return false;
    }

    Name.remove_prefix(Time_Stamp_Pattern.size());

    if (!Starts_With(Name, Separator))
    {
        return false;
    }

    Name.remove_prefix(Separator.size());

    if (!Starts_With(Name, Description))
    {
        return false;
    }

    Name.remove_prefix(Description.size());
    return Name.empty() || Name.front() == L'.' || Starts_With(Name, Separator);
}

} // namespace Elite::Session_Names
