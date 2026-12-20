// Elite FNIRSI Firmware Manager | Guided_Support.h
// USB Evidence And Diagnostic History Contracts For The Guided Workflows

#pragma once
#include "IAP_Image.h"
#include <set>
#include <string_view>

// This File Describes One Meter That Passed Every Check. It Is Private And Not Part Of The Public Source
#if __has_include("Private/Qualified_Meter.h")
#include "Private/Qualified_Meter.h"
#else
namespace Elite::Guided
{
inline constexpr bool Has_Qualified_Meter = false;
inline constexpr wchar_t Full_Scope_Serial[] = L"";
inline constexpr wchar_t Full_Scope_Calibration_SHA[] = L"";
} // namespace Elite::Guided
#endif

namespace Elite::Guided
{
inline constexpr wchar_t Minimal_Link_SHA[] = L"2eeb97bc6c1d16a17dfecfe884197411678a1da705aee88394370e38b050936b";
inline constexpr wchar_t Full_Scope_SHA[] = L"97f44b86ab30c257b89ecaf5ecd8e5df886fd198c9b8aab666ad229acfc61e1d";

// Required Fields From A Completed Read-Only Scope Preflight Report
struct Scope_Preflight
{
    std::string Backup_Name, Backup_SHA;
};

// Parse Only A Verified Same-Unit Minimal Readback And Safe Local Backup Filename
bool Parse_Scope_Preflight(const IAP::Byte_Array& Report, Scope_Preflight& Result);

// Recognize Only Explicitly Completed Or Cancelled Read-Only Scope Preparation
bool Scope_Resume_Result(std::string_view Result);

// Match The Original Factory Calibration Table Of The Qualified Meter
bool Scope_Baseline_Matches(std::wstring_view Serial, std::wstring_view Table_Hash, std::size_t Non_FF);

// Require The Exact Image, Qualified Serial And Validated Preflight
bool Scope_Upgrade_Allowed(std::wstring_view Serial, std::wstring_view Firmware_Hash, bool Preflight_Passed);

// Retry Only A Transient Windows Volume Lock Failure Before Any Firmware Write
inline constexpr unsigned Maximum_IAP_Lock_Attempts = 15;
inline constexpr unsigned IAP_Lock_Attempts_Per_Group = 5;
bool Can_Retry_IAP_Lock(unsigned Windows_Error, unsigned Attempts, bool Write_Attempted);

// USB States Recognized By The Manager; Unknown And Conflicting Modes Are Explicit
enum class USB_Mode
{
    Not_Enumerated,
    IAP,
    Storage_Sharing,
    Stock_USB,
    HID_Candidate,
    HID_Ready,
    Conflict,
    Enumeration_Error,
    Identity_Uncertain,
    Multiple_Instruments
};

// Enumeration Flags And A Set Of Observed Physical Serial Numbers
struct USB_Evidence
{
    bool Complete = true, IAP = false, Sharing = false, Stock_USB = false, HID_Candidate = false, HID_Ready = false;
    bool Identity_Uncertain = false;
    std::set<std::wstring> Serials;
};

// Check The Supported Uppercase Hexadecimal Serial Format
bool Is_Valid_Serial(std::wstring_view Serial);

// Parse A Matching Physical USB Root Instance ID
std::wstring Serial_From_USB_Instance(std::wstring_view Upper_ID, bool Custom_HID);

// Parse A Matching Storage Instance ID And Supported Revision
std::wstring Serial_From_Storage_Instance(std::wstring_view Upper_ID, bool IAP);

// Return The Unique Physical Serial Or An Empty String On Ambiguity
std::wstring Unique_Serial(const USB_Evidence& Evidence);

// Require One Valid Identity Matching The Bound Serial When Supplied
bool Matches_Bound_Serial(const USB_Evidence& Evidence, std::wstring_view Expected);

// Classify Current Evidence Conservatively
USB_Mode Classify(const USB_Evidence& Evidence);

// Return Human-Readable Text For An Enumerated Mode
const wchar_t* Describe(USB_Mode Mode);

// Check That A Report Explicitly Identifies The Requested Target Once
bool Report_Belongs_To_Serial(const IAP::Byte_Array& Report, std::wstring_view Serial);

// Read A Single Exact Stored ZIP Report; Reject Invalid Bounds, Format Or CRC
bool Read_Stored_Report(const IAP::Byte_Array& Archive, const std::string& Name, IAP::Byte_Array& Report);
} // namespace Elite::Guided
