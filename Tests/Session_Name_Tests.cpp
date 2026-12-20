// =====================================================
// Elite Automation Limited
// David Gowland
// 2026
// =====================================================
//
// File: Session_Name_Tests.cpp
// Description: Session Name Checks
//
// Revision History:
// 2026-12-18 - Initial Version
//
// =====================================================

#include "../Source/Session_Name.h"

#include <iostream>

using Elite::Session_Names::Is_Session_Name;
using Elite::Session_Names::Make_Session_Name;

namespace
{

int Checks = 0;
int Failures = 0;

void Check(bool Passed, const char* Description)
{
    ++Checks;

    if (!Passed)
    {
        ++Failures;
        std::cout << "FAIL " << Description << '\n';
    }
}

} // namespace

int main()
{
    const std::wstring Stamp = L"2026-12-18_20-31-05-752";
    const auto Name = Make_Session_Name(Stamp, L"Full Scope Upgrade");

    Check(Name == L"2026-12-18_20-31-05-752 - Full Scope Upgrade", "Name Starts With Its Date");
    Check(Is_Session_Name(Name, L"Full Scope Upgrade"), "Present Folder Name Recognized");
    Check(Is_Session_Name(Name + L" - C0FFEE123456.zip", L"Full Scope Upgrade"), "Present ZIP Name Recognized");
    Check(Is_Session_Name(Name + L".zip", L"Full Scope Upgrade"), "Present ZIP Name Without Serial Recognized");
    Check(Is_Session_Name(Name + L" - C0FFEE123456 - Export 2.zip", L"Full Scope Upgrade"),
          "Present Repeated Export Recognized");
    Check(Is_Session_Name(L"FNIRSI_Full_Scope_Upgrade_" + Stamp, L"Full Scope Upgrade"), "Older Folder Recognized");
    Check(Is_Session_Name(L"FNIRSI_IAP_Diagnostics_" + Stamp + L"_C0FFEE123456.zip", L"IAP Diagnostics"),
          "Older ZIP Recognized");
    Check(Is_Session_Name(L"FNIRSI_Commission_" + Stamp, L"Commission"), "Older Commission Recognized");

    Check(!Is_Session_Name(Name, L"Commission"), "Different Description Rejected");
    Check(!Is_Session_Name(Name, L"Full Scope"), "Partial Description Rejected");
    Check(!Is_Session_Name(Name + L"ded", L"Full Scope Upgrade"), "Longer Description Rejected");
    Check(!Is_Session_Name(L"FNIRSI_Full_Scope_Upgrade", L"Full Scope Upgrade"), "Older Name Without A Date Rejected");
    Check(!Is_Session_Name(L"2026-12-18 - Full Scope Upgrade", L"Full Scope Upgrade"), "Short Date Rejected");
    Check(!Is_Session_Name(L"2026-12-18_20-31-0x-752 - Full Scope Upgrade", L"Full Scope Upgrade"),
          "Damaged Date Rejected");
    Check(!Is_Session_Name(L"Full Scope Upgrade", L"Full Scope Upgrade"), "Missing Date Rejected");
    Check(!Is_Session_Name(L"", L"Full Scope Upgrade"), "Empty Name Rejected");
    Check(!Is_Session_Name(Stamp, L"Commission"), "Date Alone Rejected");
    Check(!Is_Session_Name(Stamp + L" - ", L"Commission"), "Missing Description Rejected");

    if (Failures == 0)
    {
        std::cout << Checks << " Checks Passed\n";
    }

    return Failures == 0 ? 0 : 1;
}
