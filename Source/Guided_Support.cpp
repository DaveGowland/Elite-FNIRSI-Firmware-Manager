// Elite FNIRSI Firmware Manager | Guided_Support.cpp
// Portable USB Identity, Mode Classification And Diagnostic Archive Inspection
// All Identity Or Parsing Failures Are Handled Conservatively

#include "Guided_Support.h"
#include <algorithm>
#include <map>
#include <sstream>

namespace Elite::Guided
{

// Parse The Exact Successful Preflight Record Without Accepting Ambiguous Or Unsafe Fields
bool Parse_Scope_Preflight(const IAP::Byte_Array& Report, Scope_Preflight& Result)
{
    Result = {};

    if (Report.empty() || Report.size() > 16384) return false;

    std::map<std::string, std::string> Fields;
    std::istringstream Stream(std::string(Report.begin(), Report.end()));
    std::string Line;

    while (std::getline(Stream, Line))
    {
        if (!Line.empty() && Line.back() == '\r') Line.pop_back();

        const auto Split = Line.find(": ");
        if (Split == std::string::npos) continue;

        if (!Fields.emplace(Line.substr(0, Split), Line.substr(Split + 2)).second) return false;
    }

    // Convert Only Known ASCII Constants Without Implicit wchar_t Narrowing
    const auto ASCII_Text = [](std::wstring_view Value)
    {
        std::string Result;
        Result.reserve(Value.size());
        for (const auto Character : Value)
            Result.push_back(static_cast<char>(Character));
        return Result;
    };

    if (!Has_Qualified_Meter)
    {
        return false;
    }

    const auto Serial = ASCII_Text(Full_Scope_Serial);
    const auto Minimal = ASCII_Text(Minimal_Link_SHA);
    const auto Table = ASCII_Text(Full_Scope_Calibration_SHA);

    if (Fields["Target serial"] != Serial || Fields["Readback expected SHA256"] != Minimal ||
        Fields["Actual application SHA256"] != Minimal ||
        Fields["Original same-unit scope qualification calibration baseline"] != "MATCH" ||
        Fields["Calibration read twice and saved file readback"] != "MATCH; bytes: 4096" ||
        Fields["Calibration table SHA256"] != Table || Fields["Table non-FF bytes"] != "248 / 248" ||
        Fields["Calibration baseline required"] != "YES" || Fields["Recognized application"] != "Minimal Link" ||
        Fields["Known SHA-256 comparison"] != "MATCH" || Fields["Application byte-for-byte comparison"] != "MATCH" ||
        Fields["Firmware verification"] != "MATCH")
        return false;

    const auto& Backup = Fields["Private local backup"];
    const auto Prefix = "Calibration_" + Serial + "_";
    const auto& Hash = Fields["Whole 4 KB SHA256"];

    // A Backup Name Is A Single ASCII Filename With A Timestamp And BIN Extension
    if (Backup.size() != Prefix.size() + 23 + 4 || Backup.rfind(Prefix, 0) != 0 ||
        Backup.substr(Backup.size() - 4) != ".bin" ||
        !std::all_of(Backup.begin() + static_cast<std::ptrdiff_t>(Prefix.size()), Backup.end() - 4, [](char Character)
                     { return (Character >= '0' && Character <= '9') || Character == '-' || Character == '_'; }) ||
        Hash.size() != 64 ||
        !std::all_of(Hash.begin(), Hash.end(), [](char Character)
                     { return (Character >= '0' && Character <= '9') || (Character >= 'a' && Character <= 'f'); }))
        return false;

    Result = {Backup, Hash};
    return true;
}

// Explicit No-Write Completion Is Required Before An Earlier Session Can Be Resumed
bool Scope_Resume_Result(std::string_view Result)
{
    return Result == "SCOPE UPGRADE STOPPED - IAP not detected or wait cancelled. Nothing written.\n" ||
           Result == "SCOPE PREFLIGHT COMPLETE - Nothing written. Resume with ENABLE LIVE SCOPE in Firmware Upgrade "
                     "mode.\n" ||
           Result == "SCOPE UPGRADE CANCELLED - Operator declined. Nothing written.\n";
}

// Match The Original Same-Unit Calibration Table Without Exporting Raw Calibration
bool Scope_Baseline_Matches(std::wstring_view Serial, std::wstring_view Table_Hash, std::size_t Non_FF)
{
    return Has_Qualified_Meter && Serial == Full_Scope_Serial && Table_Hash == Full_Scope_Calibration_SHA && Non_FF == 248;
}

// Authorization Is Specific To A Validated Guided Preflight And The Exact Candidate
bool Scope_Upgrade_Allowed(std::wstring_view Serial, std::wstring_view Firmware_Hash, bool Preflight_Passed)
{
    return Has_Qualified_Meter && Preflight_Passed && Serial == Full_Scope_Serial && Firmware_Hash == Full_Scope_SHA;
}

// Only Access Denied, Sharing Violation, Lock Violation And Resource Busy Are Retryable
bool Can_Retry_IAP_Lock(unsigned Windows_Error, unsigned Attempts, bool Write_Attempted)
{
    return !Write_Attempted && Attempts < Maximum_IAP_Lock_Attempts &&
           (Windows_Error == 5 || Windows_Error == 32 || Windows_Error == 33 || Windows_Error == 170);
}

// Accept Only A Nonzero, 12-Character Uppercase ASCII Hexadecimal USB Serial
bool Is_Valid_Serial(std::wstring_view Serial)
{
    if (Serial.size() != 12) return false;
    bool Nonzero = false;
    for (const auto Character : Serial)
    {
        if (!((Character >= L'0' && Character <= L'9') || (Character >= L'A' && Character <= L'F'))) return false;
        Nonzero |= Character != L'0';
    }
    return Nonzero;
}

// Extract The Serial From An Exact Matching Physical USB Root Instance ID
std::wstring Serial_From_USB_Instance(std::wstring_view Instance_ID, bool Custom_HID)
{
    const std::wstring_view Prefix = Custom_HID ? L"USB\\VID_1209&PID_0001\\" : L"USB\\VID_2E3C&PID_5720\\";
    if (Instance_ID.size() != Prefix.size() + 12 || Instance_ID.substr(0, Prefix.size()) != Prefix) return {};
    const auto Value = Instance_ID.substr(Prefix.size());
    return Is_Valid_Serial(Value) ? std::wstring(Value) : std::wstring();
}

// Extract A Serial From A Supported AT32 Storage Instance, Including Revision And LUN
std::wstring Serial_From_Storage_Instance(std::wstring_view Instance_ID, bool IAP)
{
    const std::wstring_view Prefix =
        IAP ? L"USBSTOR\\DISK&VEN_AT32&PROD_MSC_IAP&REV_2.00\\" : L"USBSTOR\\DISK&VEN_AT32&PROD_DISK0&REV_2.00\\";
    if (Instance_ID.size() != Prefix.size() + 14 || Instance_ID.substr(0, Prefix.size()) != Prefix ||
        Instance_ID.substr(Instance_ID.size() - 2) != L"&0")
        return {};
    const auto Value = Instance_ID.substr(Prefix.size(), 12);
    return Is_Valid_Serial(Value) ? std::wstring(Value) : std::wstring();
}

// Return A Serial Only When Enumeration Is Complete And Identity Is Unambiguous
std::wstring Unique_Serial(const USB_Evidence& Evidence)
{
    if (!Evidence.Complete || Evidence.Identity_Uncertain || Evidence.Serials.size() != 1 ||
        !Is_Valid_Serial(*Evidence.Serials.begin()))
        return {};
    return *Evidence.Serials.begin();
}

// Ensure The Uniquely Discovered Serial Agrees With The Existing Session Binding
bool Matches_Bound_Serial(const USB_Evidence& Evidence, std::wstring_view Expected)
{
    const auto Serial = Unique_Serial(Evidence);
    return !Serial.empty() && (Expected.empty() || Serial == Expected);
}

// Classify USB Evidence Without Interpreting Missing Enumeration As A Confirmed Mode
USB_Mode Classify(const USB_Evidence& Evidence)
{
    // A Partial Enumeration Cannot Establish A Trustworthy Mode
    if (!Evidence.Complete) return USB_Mode::Enumeration_Error;
    if (Evidence.Serials.size() > 1) return USB_Mode::Multiple_Instruments;
    if (Evidence.Identity_Uncertain) return USB_Mode::Identity_Uncertain;
    if ((Evidence.IAP && Evidence.Sharing) ||
        ((Evidence.IAP || Evidence.Sharing || Evidence.Stock_USB) && (Evidence.HID_Candidate || Evidence.HID_Ready)))
        return USB_Mode::Conflict;
    if (Evidence.HID_Ready) return USB_Mode::HID_Ready;
    if (Evidence.HID_Candidate) return USB_Mode::HID_Candidate;
    if (Evidence.IAP) return USB_Mode::IAP;
    if (Evidence.Sharing) return USB_Mode::Storage_Sharing;
    if (Evidence.Stock_USB) return USB_Mode::Stock_USB;
    return USB_Mode::Not_Enumerated;
}

// Translate The USB Classification To The Operator-Facing Status Text
const wchar_t* Describe(USB_Mode Mode)
{
    switch (Mode)
    {
        case USB_Mode::IAP:
            return L"Firmware Upgrade (IAP)";
        case USB_Mode::Storage_Sharing:
            return L"USB Sharing (SCOPE)";
        case USB_Mode::Stock_USB:
            return L"Stock-style USB; mode not confirmed";
        case USB_Mode::HID_Candidate:
            return L"Custom HID candidate; identity/report check not passed";
        case USB_Mode::HID_Ready:
            return L"Custom HID interface validated";
        case USB_Mode::Conflict:
            return L"Conflicting USB interfaces; reconnect or investigate";
        case USB_Mode::Enumeration_Error:
            return L"USB enumeration incomplete";
        case USB_Mode::Identity_Uncertain:
            return L"USB identity not safely established";
        case USB_Mode::Multiple_Instruments:
            return L"Multiple possible instruments - connect only one";
        default:
            return L"No matching USB interface visible (actual meter mode unknown)";
    }
}

// Accept One Exact Target-Serial Report Field; Reject Conflicting Or Embedded Identities
bool Report_Belongs_To_Serial(const IAP::Byte_Array& Report, std::wstring_view Serial)
{
    if (!Is_Valid_Serial(Serial)) return false;
    const std::string Text(Report.begin(), Report.end());
    // IsValidSerial Guarantees ASCII Hexadecimal Characters Before Conversion
    std::string Expected = "Target serial: ";
    Expected.reserve(Expected.size() + Serial.size());
    for (const wchar_t Character : Serial)
        Expected.push_back(static_cast<char>(Character));

    // Only One Exact Target-Serial Field Is Accepted, Even If Another Is Identical
    unsigned Count = 0;
    for (size_t Start = 0; Start < Text.size();)
    {
        auto End = Text.find('\n', Start);
        if (End == std::string::npos) End = Text.size();
        auto Line = Text.substr(Start, End - Start);
        if (!Line.empty() && Line.back() == '\r') Line.pop_back();
        if (Line.rfind("Target serial: ", 0) == 0)
        {
            if (Line != Expected) return false;
            ++Count;
        }
        if (End == Text.size()) break;
        Start = End + 1;
    }
    return Count == 1;
}

// Read One Exact Stored ZIP Entry With Bounds, Format And CRC Validation
bool Read_Stored_Report(const IAP::Byte_Array& Archive, const std::string& Name, IAP::Byte_Array& Report)
{
    Report.clear();
    if (Archive.size() > 16 * 1024 * 1024 || Name.empty() || Name.find('/') != std::string::npos ||
        Name.find('\\') != std::string::npos)
        return false;
    auto Read_U16 = [&](size_t Position)
    { return unsigned(Archive[Position]) | (unsigned(Archive[Position + 1]) << 8); };
    auto Read_U32 = [&](size_t Position)
    {
        return std::uint32_t(Archive[Position]) | (std::uint32_t(Archive[Position + 1]) << 8) |
               (std::uint32_t(Archive[Position + 2]) << 16) | (std::uint32_t(Archive[Position + 3]) << 24);
    };

    // Walk Local ZIP Headers Within The Archive Bounds; Never Extract A Pathname
    size_t Offset = 0;
    bool Found = false, At_Central_Directory = false;
    IAP::Byte_Array Extracted;
    while (Offset + 4 <= Archive.size())
    {
        const auto Signature = Read_U32(Offset);
        if (Signature == 0x02014b50 || Signature == 0x06054b50)
        {
            At_Central_Directory = true;
            break;
        }
        if (Signature != 0x04034b50 || Archive.size() - Offset < 30) return false;
        if ((Read_U16(Offset + 6) & ~0x800u) != 0 || Read_U16(Offset + 8) != 0) return false;
        const auto CRC = Read_U32(Offset + 14), Compressed = Read_U32(Offset + 18),
                   Uncompressed = Read_U32(Offset + 22);
        if (Compressed != Uncompressed) return false;
        const auto Name_Length = Read_U16(Offset + 26), Extra_Length = Read_U16(Offset + 28);
        const auto Start = Offset + 30 + Name_Length + Extra_Length;
        if (Start > Archive.size() || Compressed > Archive.size() - Start) return false;
        const std::string Item(Archive.begin() + Offset + 30, Archive.begin() + Offset + 30 + Name_Length);
        if (Item == Name)
        {
            if (Found || Compressed > 1024 * 1024) return false;
            Extracted.assign(Archive.begin() + Start, Archive.begin() + Start + Compressed);
            if (IAP::CRC32(Extracted) != CRC) return false;
            Found = true;
        }
        Offset = Start + Compressed;
    }
    if (!Found || !At_Central_Directory) return false;
    Report = std::move(Extracted);
    return true;
}
} // namespace Elite::Guided
