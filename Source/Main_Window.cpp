// =====================================================
// Elite Automation Limited
// David Gowland
// 2026
// =====================================================
//
// File: Main_Window.cpp
// Description: Application Shell, Guided Commissioning And Verification Workflows.
// Coordinates The Windows UI, Local Session Files, Guarded IAP Transfers And HID Readback.
// Device Operations Run On A Worker; User Interaction Is Marshalled To The Window
//
// Revision History:
// 2026-12-18 - Renamed From MainWindow.cpp And Converted To The Elite FNIRSI Coding Standard
//
// =====================================================

#define NOMINMAX
#include <windows.h>
#include <commctrl.h>
#include <dbt.h>
#include <cwchar>
#include <cwctype>
#include <commdlg.h>
#include <shellapi.h>
#include <shlobj.h>
#include <richedit.h>
#include <bcrypt.h>
#include "Data_Folder.h"
#include "IAP_Image.h"
#include "Instrument_Device.h"
#include "HID_Readback.h"
#include "Message_Kind.h"
#include "Guided_Support.h"
#include "Resource_IDs.h"
#include "Session_Name.h"
#include "Settings_File.h"
#include "Splash_Screen.h"
#include "Structured_Log.h"
#include "Write_Journal.h"
#include <atomic>
#include <chrono>
#include <set>
#include <algorithm>
#include <cstdint>
#include <fstream>
#include <functional>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <thread>
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "comdlg32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "bcrypt.lib")
#pragma comment(lib, "uuid.lib")

namespace
{

namespace fs = std::filesystem;
namespace IAP = Elite::IAP;
namespace Device = Elite::Device;
namespace Guide = Elite::Guided;

// Release Identity And Allowlisted Firmware / Bootloader Fingerprints
constexpr wchar_t App_Title[] = L"Elite FNIRSI Firmware Manager V1.0.0.16";
constexpr wchar_t App_Version[] = L"V1.0.0.16";
constexpr UINT Splash_Milliseconds = 2500;
constexpr auto& Known_Minimal_SHA = Guide::Minimal_Link_SHA;
constexpr auto& Known_Scope_SHA = Guide::Full_Scope_SHA;
constexpr wchar_t Known_Snapshot_SHA[] = L"249d4db4ecba75b177c09b55ba0a0c1607e54abd339779992ea25a03a3513efc";
constexpr wchar_t Known_Stock_SHA[] = L"a17c5c35c97bb898f15672a1747bc1041d8ed507c16999ddba0d1e4e2ec0c760";

// Messages Used To Marshal Worker Progress, Prompts And Status To The GUI Thread
constexpr UINT Message_Log = WM_APP + 1;
constexpr UINT Message_Progress = WM_APP + 2;
constexpr UINT Message_Done = WM_APP + 3;
constexpr UINT Message_Guide_State = WM_APP + 4;
constexpr UINT Message_Guide_Confirm = WM_APP + 5;
constexpr UINT Message_Pick_Firmware = WM_APP + 6;
constexpr UINT Message_Scope_Ready = WM_APP + 7;

// Consecutive Window Command IDs; Keep Their Ordering Aligned With The Button Labels
enum Window_Command
{
    Command_Detect = 101,
    Command_Capture,
    Command_Open_Snapshot,
    Command_Inspect_Firmware,
    Command_Simulate,
    Command_Save_ZIP,
    Command_Open_ZIP_Folder,
    Command_Open_Program,
    Command_View_Sector,
    Command_Copy_Log,
    Command_Open_Session,
    Command_Prepare_Calibration,
    Command_Upload_Verified,
    Command_Backup_Verify,
    Command_Start_Guided_Check,
    Command_Start_Guided_Update,
    Command_Cancel_Wait,
    Command_Toggle_Advanced,
    Command_Open_Calibration,
    Command_Open_Help,
    Command_Start_Full_Scope_Update
};

// Updates The Date And Time Once A Second
constexpr UINT_PTR Clock_Timer = 1;
constexpr int Clock_Width = 190;

// Main-Window Control Instances And Manual Filename
constexpr int Button_Count = 21;
constexpr wchar_t Help_Manual_Name[] = L"Elite FNIRSI Firmware Manager Help.html";
constexpr GUID Disk_Interface_GUID = {0x53f56307, 0xb6bf, 0x11d0, {0x94, 0xf2, 0x00, 0xa0, 0xc9, 0x1e, 0xfb, 0x8b}};

// Synchronous UI Message Payload For A Verified Firmware File Selection
struct Firmware_Selection
{
    bool Stock;
    fs::path Path;
    bool Scope = false;
};

// Instruction, Instrument Identity And Cancellation State Sent To The GUI Thread
struct Guide_State_Message
{
    std::wstring Text;
    std::wstring Serial;
    bool Waiting;
};

// Distinguishes A Stopped Transfer, Acknowledged Transfer And Uncertain Final Reply
enum class Transfer_Outcome
{
    Stopped,
    Volume_Busy_No_Write,
    Sent,
    Final_Uncertain
};

/// <summary>Main Window, Its Controls, Fonts And Device Notification</summary>
struct Main_Controls_State
{
    HWND Window = nullptr;
    HWND Log_View = nullptr;
    HWND Hex_View = nullptr;
    HWND Status_View = nullptr;
    HWND Progress_View = nullptr;
    HWND LBA_Edit = nullptr;
    HWND Path_View = nullptr;
    HWND Guide_View = nullptr;
    HWND Identity_View = nullptr;
    HWND Clock_View = nullptr;
    // The Meaning Of The Text Now Shown, Used For Its Color
    Elite::Manager::Message_Kind Status_Kind = Elite::Manager::Message_Kind::Good;
    Elite::Manager::Message_Kind Guide_Kind = Elite::Manager::Message_Kind::Normal;
    HWND Buttons[Button_Count]{};
    HFONT Fixed_Font = nullptr;
    HFONT Guide_Font = nullptr;
    HFONT Status_Font = nullptr;
    HDEVNOTIFY Device_Notification = nullptr;
};

/// <summary>Program-Relative Folders And Settings Files</summary>
struct Program_Paths_State
{
    // Help File And Development Records. The Same As The Program Folder Unless The Program Was Installed
    fs::path Supplied_Folder;
    fs::path Program_Folder;
    fs::path Logs_Root;
    fs::path Diagnostics_Root;
    fs::path ZIP_Root;
    fs::path Firmware_Root;
    fs::path Legacy_Settings;
    fs::path Output_Root;
    fs::path Settings;
};

/// <summary>Present Session Folders, Reports And Bound Instrument Serial</summary>
struct Session_State
{
    fs::path Folder;
    fs::path Log_Folder;
    fs::path Log_File;
    std::wstring Name; // The Same In The Log Files And The Firmware Write Record
    fs::path Last_ZIP;
    fs::path Previous_ZIP;
    std::wstring Serial;
    std::vector<fs::path> Report_Files;
};

/// <summary>Workflow State. A Live Plan Is Required For Physical Upload And Is Invalidated After Use</summary>
struct Workflow_State
{
    bool Busy = false;
    bool Live_Capture = false;
    bool Plan_Ready = false;
    bool Compatibility_Confirmed = false;
    // Cancellation Is Limited To Polling Waits, Not Device Programming
    std::atomic<bool> Cancel_Requested{false};
    bool Waiting_For_Meter = false;
    bool Advanced_Visible = false;
    std::wstring Guide_Text =
        Guide::Has_Qualified_Meter
            ? L"Connect Only One FNIRSI 2C53T. Choose CHECK / BACK UP For A Modified Meter, COMMISSION NEW "
              L"2C53T For A Compatible Factory Meter, Or ENABLE LIVE SCOPE For The Experimental Waveform "
              L"Firmware Upgrade (Original Development Meter Only)."
            : L"Connect Only One FNIRSI 2C53T. Choose CHECK / BACK UP For A Modified Meter, Or COMMISSION NEW "
              L"2C53T For A Compatible Factory Meter.";
};

/// <summary>Present Capture, Firmware Selection And Transfer Target</summary>
struct Loaded_Data_State
{
    fs::path Firmware_Path;
    IAP::Byte_Array Snapshot;
    IAP::Byte_Array Firmware;
    Device::Device_Target Target;
    std::wstring Firmware_Hash;
};

/// <summary>Saved Preferences And Any Startup Message For The First Session Log</summary>
struct Program_Settings_State
{
    Elite::Settings::Settings_File File;
    std::wstring Notice;
};

Main_Controls_State Main_Controls;
Program_Paths_State Program_Paths;
Session_State Session;
Workflow_State Workflow;
Loaded_Data_State Loaded_Data;
Program_Settings_State Program_Settings;

// Convert UTF-8 Report Text To The Windows UTF-16 String Used By The GUI
std::wstring Wide_Text(const std::string& Text)
{
    if (Text.empty())
    {
        return {};
    }

    int Length = MultiByteToWideChar(CP_UTF8, 0, Text.data(), static_cast<int>(Text.size()), nullptr, 0);
    if (Length <= 0)
    {
        return L"(Text Conversion Failed)";
    }

    std::wstring Wide(Length, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, Text.data(), static_cast<int>(Text.size()), Wide.data(), Length);
    return Wide;
}

// Convert Windows Wide Text To UTF-8 For Portable Logs And Diagnostic Reports
std::string UTF8_Text(const std::wstring& Wide)
{
    if (Wide.empty())
    {
        return {};
    }

    int Length =
        WideCharToMultiByte(CP_UTF8, 0, Wide.data(), static_cast<int>(Wide.size()), nullptr, 0, nullptr, nullptr);
    std::string Text(Length, '\0');
    WideCharToMultiByte(CP_UTF8, 0, Wide.data(), static_cast<int>(Wide.size()), Text.data(), Length, nullptr, nullptr);
    return Text;
}

// Create A Local Sortable Timestamp; Milliseconds Reduce Session-Name Collisions
std::wstring Stamp_Text(bool Milliseconds = true)
{
    SYSTEMTIME Time{};
    GetLocalTime(&Time);
    wchar_t Buffer[64]{};
    swprintf_s(Buffer, L"%04u-%02u-%02u_%02u-%02u-%02u", Time.wYear, Time.wMonth, Time.wDay, Time.wHour, Time.wMinute,
               Time.wSecond);
    std::wstring Result = Buffer;
    if (Milliseconds)
    {
        swprintf_s(Buffer, L"-%03u", Time.wMilliseconds);
        Result += Buffer;
    }

    return Result;
}

// Calculate The Full SHA-256 Digest With The Windows CNG Provider
std::wstring SHA256_Text(const IAP::Byte_Array& Data)
{
    BCRYPT_ALG_HANDLE Algorithm = nullptr;
    if (BCryptOpenAlgorithmProvider(&Algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0)
    {
        throw std::runtime_error("SHA256 Provider Failed.");
    }

    UCHAR Digest[32]{};
    const NTSTATUS Status = BCryptHash(Algorithm, nullptr, 0, const_cast<PUCHAR>(Data.data()),
                                       static_cast<ULONG>(Data.size()), Digest, sizeof(Digest));
    BCryptCloseAlgorithmProvider(Algorithm, 0);
    if (Status != 0)
    {
        throw std::runtime_error("SHA256 Calculation Failed.");
    }

    std::wostringstream Text;
    Text << std::hex << std::setfill(L'0');
    for (auto Byte_Value : Digest)
    {
        Text << std::setw(2) << unsigned(Byte_Value);
    }

    return Text.str();
}

// Write A Complete UTF-8 Report And Fail If It Cannot Be Saved
void Write_Text(const fs::path& Path, const std::string& Text)
{
    std::ofstream File(Path, std::ios::binary | std::ios::trunc);
    File.write(Text.data(), static_cast<std::streamsize>(Text.size()));
    File.close();
    if (!File)
    {
        throw std::runtime_error("Report Write Failed.");
    }
}

// Register A Report Once For The Current Diagnostic ZIP Export
void Add_Report(const fs::path& File)
{
    if (std::find(Session.Report_Files.begin(), Session.Report_Files.end(), File) == Session.Report_Files.end())
    {
        Session.Report_Files.push_back(File);
    }
}

// Change Text Only When It Is Different, So Labels Never Flash
void Set_View_Text(HWND View, const std::wstring& Text)
{
    std::wstring Current(static_cast<size_t>(GetWindowTextLengthW(View)) + 1, L'\0');
    Current.resize(static_cast<size_t>(GetWindowTextW(View, Current.data(), static_cast<int>(Current.size()))));
    if (Current != Text)
    {
        SetWindowTextW(View, Text.c_str());
    }
}

// Show What The Program Is Doing In The Color Of Its Meaning
void Set_Status(const std::wstring& Text, Elite::Manager::Message_Kind Kind)
{
    if (Main_Controls.Status_Kind != Kind)
    {
        Main_Controls.Status_Kind = Kind;
        InvalidateRect(Main_Controls.Status_View, nullptr, TRUE);
    }

    Set_View_Text(Main_Controls.Status_View, Text);
}

// Show The PC Date And Time
void Update_Clock()
{
    SYSTEMTIME Time{};
    GetLocalTime(&Time);
    wchar_t Text[32]{};
    swprintf_s(Text, L"%04u-%02u-%02u  %02u:%02u:%02u", Time.wYear, Time.wMonth, Time.wDay, Time.wHour, Time.wMinute,
               Time.wSecond);
    Set_View_Text(Main_Controls.Clock_View, Text);
}

// Append A Line To The Edit Control, Normalizing Newlines For Win32
void Append_Log_View(const std::wstring& Text)
{
    std::wstring Normalized;
    for (size_t Index = 0; Index < Text.size(); Index++)
    {
        if (Text[Index] == L'\n' && (Index == 0 || Text[Index - 1] != L'\r'))
        {
            Normalized += L'\r';
        }

        Normalized += Text[Index];
    }

    Normalized += L"\r\n";
    SendMessageW(Main_Controls.Log_View, EM_SETSEL, WPARAM(-1), LPARAM(-1));
    CHARFORMAT2W Format{};
    Format.cbSize = sizeof(Format);
    Format.dwMask = CFM_COLOR;
    Format.crTextColor = Elite::Manager::Message_Color(Elite::Manager::Classify_Message(Text));
    SendMessageW(Main_Controls.Log_View, EM_SETCHARFORMAT, SCF_SELECTION, reinterpret_cast<LPARAM>(&Format));
    SendMessageW(Main_Controls.Log_View, EM_REPLACESEL, FALSE, reinterpret_cast<LPARAM>(Normalized.c_str()));
    // The Rich Edit Control Follows The Newest Line Only When Told To
    SendMessageW(Main_Controls.Log_View, WM_VSCROLL, SB_BOTTOM, 0);
}

// Name Of The Meaning In The Structured Log
const char* Severity_Name(Elite::Manager::Message_Kind Kind)
{
    switch (Kind)
    {
        case Elite::Manager::Message_Kind::Error:
            return "Error";

        case Elite::Manager::Message_Kind::Warning:
            return "Warning";

        case Elite::Manager::Message_Kind::Good:
            return "Good";

        default:
            return "Information";
    }
}

std::string Time_Text(bool UTC)
{
    SYSTEMTIME Time{};
    UTC ? GetSystemTime(&Time) : GetLocalTime(&Time);
    char Text[32]{};
    sprintf_s(Text, "%04u-%02u-%02u %02u:%02u:%02u.%03u", Time.wYear, Time.wMonth, Time.wDay, Time.wHour, Time.wMinute,
              Time.wSecond, Time.wMilliseconds);
    return Text;
}

// The Same Events As The Session Log, In Columns. A Failed Save Never Stops A Firmware Workflow
void Write_Structured_Log(const std::wstring& Message)
{
    const auto Path = Session.Log_File.parent_path() / L"Diagnostic_Log.csv";
    std::error_code Error;
    const bool Is_New = !fs::exists(Path, Error);
    std::ofstream File(Path, std::ios::binary | std::ios::app);
    if (Is_New)
    {
        File << Elite::Manager::Structured_Log_Header();
    }

    File << Elite::Manager::Structured_Log_Line(
        {Time_Text(true), Time_Text(false), UTF8_Text(App_Version), UTF8_Text(Session.Name), UTF8_Text(Session.Serial),
         Severity_Name(Elite::Manager::Classify_Message(Message)), UTF8_Text(Elite::Manager::Title_Text(Message))});
}

// Write A Timestamped Diagnostic Line To The Session Log And The Visible Log
void Write_Log(const std::wstring& Message)
{
    const std::wstring Line = L"[" + Stamp_Text(false) + L"] " + Elite::Manager::Title_Text(Message);
    if (!Session.Log_File.empty())
    {
        std::ofstream File(Session.Log_File, std::ios::binary | std::ios::app);
        File << UTF8_Text(Line) << '\n';
        Write_Structured_Log(Message);
    }

    SendMessageW(Main_Controls.Window, Message_Log, 0, reinterpret_cast<LPARAM>(&Line));
}

// Notify The GUI Thread Of Progress Within The Current Operation
void Show_Progress(unsigned Done, unsigned Total)
{
    SendMessageW(Main_Controls.Window, Message_Progress, Done, Total);
}

// Persist The Most Recent ZIP And Selected Firmware Paths Between Runs
// A Failed Save Is Logged Only, So It Cannot Interrupt A Firmware Workflow
void Save_Settings()
{
    Program_Settings.File.Set(L"Paths", L"Last_ZIP", Session.Last_ZIP.wstring());
    Program_Settings.File.Set(L"Paths", L"Last_Firmware", Loaded_Data.Firmware_Path.wstring());

    if (!Program_Settings.File.Save())
    {
        Write_Log(L"Settings Could Not Be Saved: " + Program_Paths.Settings.wstring());
    }
}

// Read A Path From An Older INI File Without Assuming That It Exists
fs::path Get_Legacy_Setting(const wchar_t* Key, const fs::path& Settings)
{
    if (Settings.empty())
    {
        return {};
    }

    wchar_t Buffer[32768]{};
    GetPrivateProfileStringW(L"Paths", Key, L"", Buffer, 32768, Settings.c_str());
    return Buffer;
}

// Require Diagnostic Output On An Eligible Fixed PC Drive, Not The Instrument
void Validate_Output_Folder(const fs::path& Requested)
{
    // Ordinary Diagnostic File Writes Must Also Stay Away From The Meter
    // Resolve An Existing Ancestor Before Creating Any New Directory
    fs::path Existing = fs::absolute(Requested);
    while (!fs::is_directory(Existing))
    {
        const auto Parent = Existing.parent_path();
        if (Parent == Existing || Parent.empty())
        {
            throw std::runtime_error("Output Drive Is Not Available.");
        }

        Existing = Parent;
    }

    wchar_t Volume_Root[32768]{};
    if (!GetVolumePathNameW(Existing.c_str(), Volume_Root, 32768) || GetDriveTypeW(Volume_Root) != DRIVE_FIXED)
    {
        throw std::runtime_error("Choose An Existing Fixed Local Drive For Diagnostics, Not Removable Media.");
    }

    ULARGE_INTEGER Capacity{};
    if (!GetDiskFreeSpaceExW(Volume_Root, nullptr, &Capacity, nullptr) || Capacity.QuadPart < 64ull * 1024 * 1024)
    {
        throw std::runtime_error("Diagnostic Output Refused On A Small Or Unidentified Volume.");
    }

    wchar_t Label[256]{};
    if (!GetVolumeInformationW(Volume_Root, Label, 256, nullptr, nullptr, nullptr, nullptr, 0) ||
        _wcsicmp(Label, L"IAP") == 0 || _wcsicmp(Label, L"SCOPE") == 0)
    {
        throw std::runtime_error("Diagnostic Output Refused On The Instrument Volume.");
    }
}

// Find The Supplied Files And The Folder For Logs, Settings And Backups
void Locate_Program_Folders()
{
    wchar_t Executable[32768]{};
    const DWORD Length = GetModuleFileNameW(nullptr, Executable, 32768);
    if (!Length || Length >= 32768)
    {
        throw std::runtime_error("Cannot Locate Program Directory.");
    }

    const auto Executable_Folder = fs::path(Executable).parent_path();
    if (const auto Installed =
            Elite::Manager::Installed_Data_Folder(Executable_Folder, L"Elite_FNIRSI_Firmware_Manager"))
    {
        Program_Paths.Supplied_Folder = Executable_Folder;
        Program_Paths.Program_Folder = *Installed;
        return;
    }

    // A Development Build Runs Below The Project Folder. A Single Copy Uses Its Own Folder
    Program_Paths.Supplied_Folder = Executable_Folder;
    auto Candidate = Executable_Folder;
    for (int Level = 0; Level < 7; ++Level)
    {
        if (fs::is_regular_file(Candidate / L"Elite_FNIRSI_Firmware_Manager.vcxproj"))
        {
            Program_Paths.Supplied_Folder = Candidate;
            break;
        }

        const auto Parent = Candidate.parent_path();
        if (Parent.empty() || Parent == Candidate)
        {
            break;
        }

        Candidate = Parent;
    }

    Program_Paths.Program_Folder = Program_Paths.Supplied_Folder;
}

// Create The Local Program Folders And Restore Supported Preferences
void Initialize_Settings()
{
    Locate_Program_Folders();
    Program_Paths.Output_Root = Program_Paths.Program_Folder;
    Program_Paths.Logs_Root = Program_Paths.Program_Folder / L"Logs";
    Program_Paths.Diagnostics_Root = Program_Paths.Program_Folder / L"Diagnostics";
    Program_Paths.ZIP_Root = Program_Paths.Program_Folder / L"ZIP";
    Program_Paths.Firmware_Root = Program_Paths.Program_Folder / L"Firmware";
    Program_Paths.Settings = Program_Paths.Program_Folder / L"Settings.json";
    Validate_Output_Folder(Program_Paths.Program_Folder);
    for (const auto& Folder :
         {Program_Paths.Logs_Root, Program_Paths.Diagnostics_Root, Program_Paths.ZIP_Root, Program_Paths.Firmware_Root})
    {
        Validate_Output_Folder(Folder);
        fs::create_directories(Folder);
    }

    PWSTR Local = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &Local)))
    {
        Program_Paths.Legacy_Settings =
            fs::path(Local) / L"Elite Automation" / L"FNIRSI Firmware Manager" / L"Settings.ini";
        CoTaskMemFree(Local);
    }

    const auto Load_Result = Program_Settings.File.Load(Program_Paths.Settings);
    if (Load_Result == Elite::Settings::Load_Result::Missing)
    {
        // First Run With JSON: Copy The Older Settings And Leave The INI File In Place
        const auto Old_Settings = Program_Paths.Program_Folder / L"Settings.ini";
        const bool ZIP_Imported =
            Program_Settings.File.Import_INI_Text(Old_Settings, L"Paths", L"LastZip", L"Paths", L"Last_ZIP");
        const bool Firmware_Imported =
            Program_Settings.File.Import_INI_Text(Old_Settings, L"Paths", L"LastFirmware", L"Paths", L"Last_Firmware");

        if (ZIP_Imported || Firmware_Imported)
        {
            Program_Settings.Notice =
                Program_Settings.File.Save()
                    ? L"Settings Imported From Settings.ini To Settings.json"
                    : L"Settings Were Read From Settings.ini But Settings.json Could Not Be Saved";
        }
    }
    else if (Load_Result == Elite::Settings::Load_Result::Invalid)
    {
        Program_Settings.Notice =
            Program_Settings.File.Damaged_Copy().empty()
                ? L"Settings.json Could Not Be Read Or Copied. Defaults Are In Use And Settings Will Not Be Saved"
                : L"Settings.json Was Damaged. Defaults Are In Use. Original Copied To: " +
                      Program_Settings.File.Damaged_Copy().wstring();
    }

    // Version 1.0.0.12 Saved This Name As "Last_Zip"
    Session.Last_ZIP =
        Program_Settings.File.Get_Text(L"Paths", L"Last_ZIP", Program_Settings.File.Get_Text(L"Paths", L"Last_Zip"));
    if ((Session.Last_ZIP.parent_path() != Program_Paths.ZIP_Root &&
         Session.Last_ZIP.parent_path().parent_path() != Program_Paths.ZIP_Root) ||
        !fs::is_regular_file(Session.Last_ZIP))
    {
        Session.Last_ZIP.clear();
    }

    Loaded_Data.Firmware_Path = Program_Settings.File.Get_Text(L"Paths", L"Last_Firmware");
    if (!fs::is_regular_file(Loaded_Data.Firmware_Path))
    {
        Loaded_Data.Firmware_Path = Get_Legacy_Setting(L"LastFirmware", Program_Paths.Legacy_Settings);
    }

    // Say At Once When The Last Firmware Write Was Interrupted Or Never Verified
    const Elite::Manager::Write_Journal Journal(Program_Paths.Diagnostics_Root / L"Firmware_Write_Record.jsonl");
    if (const auto Open = Journal.Find_Unverified())
    {
        Workflow.Guide_Text = Elite::Manager::Unverified_Text(*Open);
        Main_Controls.Guide_Kind = Elite::Manager::Message_Kind::Warning;
    }
}

// Session And Diagnostic File Lifecycle
// Start A New Timestamped Unbound Session And Invalidate Any Previous Live Plan
void New_Session(const std::wstring& Kind)
{
    Workflow.Live_Capture = false;
    Workflow.Plan_Ready = false;
    Workflow.Compatibility_Confirmed = false;
    Session.Serial.clear();
    Loaded_Data.Target = {};
    Validate_Output_Folder(Program_Paths.Diagnostics_Root);
    Validate_Output_Folder(Program_Paths.Logs_Root);
    Session.Log_File.clear();
    const auto Name = Elite::Session_Names::Make_Session_Name(Stamp_Text(), Kind);
    Session.Folder = Program_Paths.Diagnostics_Root / L"Unidentified" / Name;
    Session.Log_Folder = Program_Paths.Logs_Root / L"Unidentified" / Name;
    if (!fs::create_directories(Session.Folder) || !fs::create_directories(Session.Log_Folder))
    {
        throw std::runtime_error("Cannot Create Unique Diagnostic/Log Directories.");
    }

    Session.Log_File = Session.Log_Folder / L"Diagnostic_Log.txt";
    Session.Name = Stamp_Text();
    Session.Report_Files.clear();
    Add_Report(Session.Log_File);
    Add_Report(Session.Log_Folder / L"Diagnostic_Log.csv");
    Write_Log(App_Title);

    if (!Program_Settings.Notice.empty())
    {
        Write_Log(Program_Settings.Notice);
        Program_Settings.Notice.clear();
    }

    Write_Log(L"Diagnostic Session: " + Session.Folder.wstring());
    Write_Log(L"Log Folder: " + Session.Log_Folder.wstring());
    Write_Log(L"Normal Diagnostic Operations Are Read-Only; A Firmware Write Requires Separate Explicit Confirmation.");
}

// Bind One Physical Serial And Relocate The Session To Its Per-Instrument Folders
void Bind_Session(const std::wstring& Serial)
{
    if (!Guide::Is_Valid_Serial(Serial))
    {
        throw std::runtime_error("Instrument Serial Is Not Safely Established.");
    }

    if (!Session.Serial.empty())
    {
        if (Session.Serial != Serial)
        {
            throw std::runtime_error("Instrument Changed; This Session Only Permits Its Original Serial.");
        }

        return;
    }

    if (Session.Folder.empty())
    {
        throw std::runtime_error("No Active Session.");
    }

    // Move The Unbound Session Only After Its Physical Serial Is Established
    const auto Old_Folder = Session.Folder;
    const auto Old_Log_Folder = Session.Log_Folder;
    const auto New_Folder = Program_Paths.Diagnostics_Root / Serial / Old_Folder.filename();
    const auto New_Log_Folder = Program_Paths.Logs_Root / Serial / Old_Log_Folder.filename();
    Validate_Output_Folder(New_Folder.parent_path());
    Validate_Output_Folder(New_Log_Folder.parent_path());
    fs::create_directories(New_Folder.parent_path());
    fs::create_directories(New_Log_Folder.parent_path());
    if (fs::exists(New_Folder) || fs::exists(New_Log_Folder))
    {
        throw std::runtime_error("Instrument Session Already Exists.");
    }

    fs::rename(Old_Folder, New_Folder);
    try
    {
        fs::rename(Old_Log_Folder, New_Log_Folder);
    }
    catch (...)
    {
        fs::rename(New_Folder, Old_Folder);
        throw;
    }

    Session.Folder = New_Folder;
    Session.Log_Folder = New_Log_Folder;
    Session.Log_File = New_Log_Folder / L"Diagnostic_Log.txt";
    for (auto& Path : Session.Report_Files)
    {
        if (Path.parent_path() == Old_Folder)
        {
            Path = New_Folder / Path.filename();
        }
        else if (Path.parent_path() == Old_Log_Folder)
        {
            Path = New_Log_Folder / Path.filename();
        }
    }

    Session.Serial = Serial;
    const auto Identity = Session.Folder / L"Instrument_Identity.txt";
    Write_Text(Identity, "Bound USB serial: " + UTF8_Text(Serial) +
                             "\nModel/version compatibility must be confirmed separately for any physical update.\n");
    Add_Report(Identity);
    Write_Log(L"BOUND INSTRUMENT: " + Serial + L". Logs And Diagnostics Now Stored By Serial.");
}

// Create An Offline Session When An Advanced Operation Has No Active Session
void Ensure_Session()
{
    // Offline Operations Still Need A Local Report And Log Destination
    if (Session.Folder.empty())
    {
        New_Session(L"Offline");
    }
}

// Write A Non-Overwriting Stored ZIP Containing Only Explicitly Registered Reports
void Export_ZIP()
{
    Ensure_Session();
    const auto ZIP_Folder = Program_Paths.ZIP_Root / (Session.Serial.empty() ? L"Unidentified" : Session.Serial);
    Validate_Output_Folder(ZIP_Folder);
    fs::create_directories(ZIP_Folder);
    const auto Base = Session.Folder.filename().wstring() + (Session.Serial.empty() ? L"" : L" - " + Session.Serial);
    auto ZIP_Path = ZIP_Folder / (Base + L".zip");
    for (unsigned Revision = 2; fs::exists(ZIP_Path); ++Revision)
    {
        ZIP_Path = ZIP_Folder / (Base + L" - Export " + std::to_wstring(Revision) + L".zip");
    }

    Write_Log(L"Creating ZIP (Stored, No External Archiver): " + ZIP_Path.wstring());

    // Publish The Archive Only After Writing It Successfully To A Temporary File
    const auto Temporary = ZIP_Folder / (ZIP_Path.filename().wstring() + L".tmp");
    try
    {
        IAP::Save_ZIP(Temporary, Session.Report_Files);
        fs::rename(Temporary, ZIP_Path);
    }
    catch (...)
    {
        std::error_code Error_Code;
        fs::remove(Temporary, Error_Code);
        throw;
    }

    Session.Last_ZIP = ZIP_Path;
    // Do Not Append To The Exported Log After ZIP Generation Without Making
    // A New Export - The Path Above Is Included In The ZIP
    const std::wstring Completed = L"ZIP Saved: " + ZIP_Path.wstring();
    SendMessageW(Main_Controls.Window, Message_Log, 0, reinterpret_cast<LPARAM>(&Completed));
    Save_Settings();
}

// Analyze The In-Memory Virtual IAP Image And Register Its Filesystem Report
void Save_Analysis()
{
    const auto Analysis = IAP::Analyze(Loaded_Data.Snapshot);
    const auto Text = IAP::Format_Analysis(Analysis);
    const fs::path Path = Session.Folder / L"IAP_Filesystem_Analysis.txt";
    Write_Text(Path, Text);
    Add_Report(Path);
    Write_Log(Wide_Text(Text));
}

// Advanced Capture, Firmware Inspection And Offline Simulation
// Read A Uniquely Validated Live IAP Volume; Preserve Partial Captures For Diagnosis
void Capture_And_Analyze(bool Automatic_ZIP = true, bool Is_New_Session = true)
{
    if (Is_New_Session)
    {
        New_Session(L"IAP Diagnostics");
    }

    Loaded_Data.Snapshot.clear();
    Loaded_Data.Target = Device::Detect_IAP(Write_Log, Session.Serial);
    if (Loaded_Data.Target.Interface_Path.empty())
    {
        Write_Log(L"Connect Your Meter In Firmware Upgrade Mode, Then Try Again.");
        if (Automatic_ZIP || Is_New_Session)
        {
            Export_ZIP();
        }

        return;
    }

    Bind_Session(Loaded_Data.Target.Serial_Number);
    const Device::IAP_Capture Capture = Device::Capture_IAP(Loaded_Data.Target, Write_Log, Show_Progress);
    if (!Capture.Bytes.empty())
    {
        const fs::path Path = Session.Folder / (Capture.Complete ? L"IAP_Snapshot.bin" : L"IAP_Snapshot_PARTIAL.bin");
        IAP::Write_Binary(Path, Capture.Bytes);
        Add_Report(Path);
        Write_Log(L"Snapshot SHA256: " + SHA256_Text(Capture.Bytes));
    }

    if (Capture.Complete)
    {
        Loaded_Data.Snapshot = Capture.Bytes;
        Workflow.Live_Capture = true;
        Save_Analysis();
        Write_Log(L"Full Snapshot Complete. This Is A Virtual IAP Volume, NOT A Firmware Or Calibration Backup.");
    }
    else
    {
        Write_Log(L"Incomplete Capture. Offline Planning Is Disabled For Partial Snapshots.");
    }

    if (Automatic_ZIP || (Is_New_Session && !Capture.Complete))
    {
        Export_ZIP();
    }
}

// Load A Complete Saved IAP Image For Offline Analysis, Never For Physical Authorization
void Open_Saved_Snapshot(const fs::path& Path)
{
    Loaded_Data.Snapshot.clear();
    New_Session(L"Offline Analysis");
    auto Bytes = IAP::Read_Binary(Path, IAP::Disk_Bytes);
    if (Bytes.size() != IAP::Disk_Bytes)
    {
        throw std::runtime_error("Not A Complete 8,386,560-Byte Snapshot.");
    }

    Loaded_Data.Snapshot = std::move(Bytes);
    const fs::path Copy = Session.Folder / L"IAP_Snapshot.bin";
    IAP::Write_Binary(Copy, Loaded_Data.Snapshot);
    Add_Report(Copy);
    Write_Log(L"Loaded Offline Snapshot: " + Path.wstring());
    Write_Log(L"SHA256: " + SHA256_Text(Loaded_Data.Snapshot));
    Save_Analysis();
    Export_ZIP();
}

// Inspect Firmware Vectors And Hash; Invalidate Simulation Evidence When The Input Changes
void Inspect_Firmware(const fs::path& Path)
{
    Ensure_Session();
    Loaded_Data.Firmware.clear();
    Loaded_Data.Firmware_Hash.clear();
    Workflow.Plan_Ready = false;
    // A Changed Input Invalidates Previous Simulation Reports In New Exports
    Session.Report_Files.erase(std::remove_if(Session.Report_Files.begin(), Session.Report_Files.end(),
                                              [](const fs::path& Path)
                                              {
                                                  return Path.filename() == L"Offline_Transfer_Plan.csv" ||
                                                         Path.filename() == L"Offline_Transfer_Verification.txt";
                                              }),
                               Session.Report_Files.end());
    const auto File_Size = fs::file_size(Path);
    if (File_Size > IAP::App_Capacity)
    {
        throw std::runtime_error("Selected File Is Too Large For The MCU Application. Select "
                                 "APP_2C53T_V1.2.0_link_caldump.bin, Not The IAP Snapshot Or A Diagnostics ZIP.");
    }

    auto Bytes = IAP::Read_Binary(Path, IAP::App_Capacity);
    const auto Info = IAP::Inspect_Firmware(Bytes);
    const std::wstring Digest = SHA256_Text(Bytes);
    std::ostringstream Report;
    Report << "File: " << Path.filename().u8string() << "\nSize: " << Bytes.size() << "\nSHA256: " << UTF8_Text(Digest)
           << "\nStack: 0x" << std::hex << Info.Initial_Stack << "\nReset: 0x" << Info.Reset_Vector << std::dec << "\n"
           << Info.Message << "\n";
    if (Digest == Known_Minimal_SHA)
    {
        Report << "Exact previously emulator-tested minimal image.\n";
    }
    else if (Digest == Known_Scope_SHA)
    {
        Report << "Exact candidate full-scope image. Dedicated guided upgrade only.\n";
    }
    else if (Digest == Known_Stock_SHA)
    {
        Report << "Exact known stock V1.2.0 image.\n";
    }
    else
    {
        Report << "Unknown hash: inspection is not authorization to flash.\n";
    }

    const fs::path Result = Session.Folder / L"Firmware_Inspection.txt";
    Write_Text(Result, Report.str());
    Add_Report(Result);
    Write_Log(Wide_Text(Report.str()));
    if (Info.Valid)
    {
        Loaded_Data.Firmware = std::move(Bytes);
        Loaded_Data.Firmware_Hash = Digest;
        Loaded_Data.Firmware_Path = Path;
        Save_Settings();
    }
    else
    {
        Write_Log(L"Firmware Rejected For Offline Simulation.");
    }
}

// Build And Verify An Offline Staged Image, And Separately Evaluate Eligibility For Upload
void Plan_Transfer(bool Export_Now = true, bool Scope_Preflight_Passed = false)
{
    Ensure_Session();
    Workflow.Plan_Ready = false;
    if (Loaded_Data.Snapshot.empty() || Loaded_Data.Firmware.empty())
    {
        throw std::runtime_error("Capture Or Open A Complete Snapshot, Then Inspect Firmware First.");
    }

    // The Simulation Is A PC-Side Copy; No Device Is Written Here
    const auto Simulation = IAP::Simulate(Loaded_Data.Snapshot, Loaded_Data.Firmware);
    // Local Staged Image Includes User-Owned Firmware - Never Include It In
    // The Diagnostic ZIP Or Attempt To Write It To An Instrument
    const auto Private_Folder = Session.Folder / L"Private";
    Validate_Output_Folder(Private_Folder);
    fs::create_directories(Private_Folder);
    const fs::path Staged = Private_Folder / L"LOCAL_ONLY_Staged_IAP.img";
    IAP::Write_Binary(Staged, Simulation.Staged_Image);
    const fs::path Plan = Session.Folder / L"Offline_Transfer_Plan.csv";
    std::ostringstream CSV_Report;
    CSV_Report << "Step,LBA,Kind,FirmwareBytes\n";
    unsigned Step = 0;
    for (const auto& Sector : Simulation.Proposed_Order)
    {
        CSV_Report << ++Step << ',' << Sector.LBA << ',' << Sector.Kind << ',' << Sector.Payload_Bytes << '\n';
    }

    Write_Text(Plan, CSV_Report.str());
    Add_Report(Plan);
    std::ostringstream Report;
    Report << "OFFLINE SIMULATION ONLY; no physical transfer authorized.\n"
           << "Firmware SHA256: " << UTF8_Text(Loaded_Data.Firmware_Hash)
           << "\nSnapshot SHA256: " << UTF8_Text(SHA256_Text(Loaded_Data.Snapshot))
           << "\nStaged image SHA256: " << UTF8_Text(SHA256_Text(Simulation.Staged_Image))
           << "\nFirst cluster: " << Simulation.First_Cluster << "\nClusters: " << Simulation.Clusters
           << "\nPayload sectors: " << Simulation.Payload_Sectors
           << "\nFinal sector padding bytes: " << Simulation.Padding_Bytes
           << "\nRe-extracted firmware equals input: " << (Simulation.Verified ? "PASS" : "FAIL")
           << "\nMetadata first, payload sectors in ascending file order. This is a proposed ordering, not hardware "
              "validated.\n"
           << "First nominal data cluster excluded because factory IAP ignores LBA 16.\n"
           << "Every payload sector is listed even if unchanged relative to the snapshot.\n"
           << "LOCAL_ONLY_Staged_IAP.img contains proprietary firmware; excluded from diagnostic ZIP. Do not flash "
              "this disk image.\n";
    const fs::path Result = Session.Folder / L"Offline_Transfer_Verification.txt";
    Write_Text(Result, Report.str());
    Add_Report(Result);
    Write_Log(Wide_Text(Report.str()));

    // An Offline Snapshot Or Unknown Image Is Never Sufficient Authorization
    const bool Eligible =
        Workflow.Live_Capture && Guide::Is_Valid_Serial(Session.Serial) &&
        Loaded_Data.Target.Serial_Number == Session.Serial && SHA256_Text(Loaded_Data.Snapshot) == Known_Snapshot_SHA &&
        (Loaded_Data.Firmware_Hash == Known_Minimal_SHA || Loaded_Data.Firmware_Hash == Known_Stock_SHA ||
         Guide::Scope_Upgrade_Allowed(Session.Serial, Loaded_Data.Firmware_Hash, Scope_Preflight_Passed)) &&
        IAP::Validate_Physical_Plan(Loaded_Data.Snapshot, Loaded_Data.Firmware, Simulation);
    if (Eligible)
    {
        Write_Log(
            L"Known Image And Live Snapshot Passed The Restricted Physical-Plan Gate. Upload Still Requires Explicit "
            L"Confirmation.");
    }
    else
    {
        Write_Log(L"Offline Simulation Only; Physical Upload Unavailable For This Input.");
    }

    if (Export_Now)
    {
        Export_ZIP();
    }

    Workflow.Plan_Ready = Eligible;
}

// Locate And Validate The Exact Minimal Link Image, Preferring The Project Folder
fs::path Known_Calibration_Firmware()
{
    const auto File_Name = L"APP_2C53T_V1.2.0_link_caldump.bin";
    auto Matches = [&](const fs::path& Path)
    {
        try
        {
            return Path.filename() == File_Name && fs::is_regular_file(Path) && fs::file_size(Path) == 754312 &&
                   SHA256_Text(IAP::Read_Binary(Path, IAP::App_Capacity)) == Known_Minimal_SHA;
        }
        catch (...)
        {
            return false;
        }
    };

    // Prefer The Self-Contained Project Firmware Directory - A Previous Explicit
    // Operator Selection Is A Fallback, Not A Machine-Specific Downloads Search
    for (const auto& Path :
         {Program_Paths.Firmware_Root / File_Name, Program_Paths.Program_Folder / File_Name, Loaded_Data.Firmware_Path})
    {
        if (Matches(Path))
        {
            return Path;
        }
    }

    return {};
}

// Locate The Exact Full Scope Candidate In The Program Folder Or Its Build Record
fs::path Known_Scope_Firmware()
{
    const auto File_Name = L"APP_2C53T_V1.2.0_link_scope.bin";
    for (const auto& Path :
         {Program_Paths.Firmware_Root / File_Name, Program_Paths.Program_Folder / L"Development" / L"Build Records" /
                                                       L"2026-12-17_16-31-54 - Full Scope Firmware" / File_Name})
    {
        try
        {
            if (fs::is_regular_file(Path) && fs::file_size(Path) == 754312 &&
                SHA256_Text(IAP::Read_Binary(Path, IAP::App_Capacity)) == Known_Scope_SHA)
            {
                return Path;
            }
        }
        catch (...)
        {
        }
    }

    return {};
}

// Prepare A Live Plan For The Known Minimal Firmware Without Issuing Any Writes
void Prepare_Calibration_Plan(const fs::path& Path, bool Is_New_Session = true)
{
    const auto Bytes = IAP::Read_Binary(Path, IAP::App_Capacity);
    if (Bytes.size() != 754312 || !IAP::Inspect_Firmware(Bytes).Valid || SHA256_Text(Bytes) != Known_Minimal_SHA)
    {
        throw std::runtime_error("Not The Previously Validated 754,312-Byte Minimal Calibration Image. No Capture Or "
                                 "Transfer Was Attempted.");
    }

    Capture_And_Analyze(false, Is_New_Session);
    if (Loaded_Data.Snapshot.empty())
    {
        throw std::runtime_error("Capture Incomplete; Calibration Preparation Halted.");
    }

    try
    {
        Inspect_Firmware(Path);
        if (Loaded_Data.Firmware_Hash != Known_Minimal_SHA)
        {
            throw std::runtime_error("Firmware Changed After Initial Validation.");
        }

        Plan_Transfer(Is_New_Session);
        Write_Log(L"Calibration Transfer Plan Prepared. Awaiting Explicit Upload Verified Confirmation.");
    }
    catch (...)
    {
        Write_Log(L"Calibration Preparation Did Not Complete; Exporting Available Diagnostics.");
        if (Is_New_Session)
        {
            Export_ZIP();
        }

        throw;
    }
}

// Locate The Exact Factory V1.2.0 Recovery Image In The Local Program Directory
fs::path Stock_Recovery_Path()
{
    const auto File_Name = L"APP_2C53T_V1.2.0_251015.bin";
    for (const auto& Path : {Program_Paths.Firmware_Root / File_Name, Program_Paths.Program_Folder / File_Name})
    {
        try
        {
            if (fs::is_regular_file(Path) && fs::file_size(Path) == 751232 &&
                SHA256_Text(IAP::Read_Binary(Path, IAP::App_Capacity)) == Known_Stock_SHA)
            {
                return Path;
            }
        }
        catch (...)
        {
        }
    }

    return {};
}

// Every Firmware Write Of Every Meter, Kept After A Crash Or A Power Failure
Elite::Manager::Write_Journal Firmware_Journal()
{
    return Elite::Manager::Write_Journal(Program_Paths.Diagnostics_Root / L"Firmware_Write_Record.jsonl");
}

// Save One Step Of A Firmware Write. Throws When It Is Not On The Disk
void Record_Write(Elite::Manager::Write_Stage Stage, const std::string& Operation, const std::wstring& Firmware_Hash)
{
    Firmware_Journal().Add({Time_Text(true), UTF8_Text(App_Version), Operation, UTF8_Text(Session.Serial),
                            UTF8_Text(Firmware_Hash), Stage});
}

// After The Write Started, A Failed Save May Not Change What Happens Next
void Record_Write_Result(Elite::Manager::Write_Stage Stage, const std::string& Operation,
                         const std::wstring& Firmware_Hash) noexcept
{
    try
    {
        Record_Write(Stage, Operation, Firmware_Hash);
    }
    catch (const std::exception& Exception)
    {
        Write_Log(L"WARNING: Firmware Write Result Not Recorded: " + Wide_Text(Exception.what()));
    }
}

// Execute One Explicitly Authorized, Identity-Bound Transfer Through The Restricted Writer
// A Failed Or Uncertain Transfer Is Reported Without An Automatic Retry
Transfer_Outcome Flash_Approved_Image(const fs::path& Recovery_Path, bool Export_Now = true,
                                      bool Scope_Preflight_Passed = false,
                                      const Device::Lock_Retry_Callback& Retry_Lock = {},
                                      const Device::Begin_Write_Callback& Begin_Write = {})
{
    if (!Workflow.Plan_Ready || !Workflow.Live_Capture || !Workflow.Compatibility_Confirmed ||
        !Guide::Is_Valid_Serial(Session.Serial) || Loaded_Data.Target.Serial_Number != Session.Serial ||
        Loaded_Data.Snapshot.empty() || Loaded_Data.Firmware.empty())
    {
        throw std::runtime_error("Prepare A Live Verified Transfer Plan First.");
    }

    // Consume The Authorization Before Starting The Transfer, Even If It Later Fails
    Workflow.Plan_Ready = false;
    Workflow.Live_Capture = false;
    Workflow.Compatibility_Confirmed = false;
    Transfer_Outcome Outcome = Transfer_Outcome::Stopped;
    const auto Operation = UTF8_Text(Session.Name);
    bool Write_Started = false;
    std::ostringstream Report;
    Report << "Firmware SHA256: " << UTF8_Text(Loaded_Data.Firmware_Hash)
           << "\nTarget serial: " << UTF8_Text(Session.Serial) << "\n";
    try
    {
        const bool Scope_Authorized =
            Guide::Scope_Upgrade_Allowed(Session.Serial, Loaded_Data.Firmware_Hash, Scope_Preflight_Passed);

        if (SHA256_Text(Loaded_Data.Snapshot) != Known_Snapshot_SHA ||
            SHA256_Text(Loaded_Data.Firmware) != Loaded_Data.Firmware_Hash ||
            (Loaded_Data.Firmware_Hash != Known_Minimal_SHA && Loaded_Data.Firmware_Hash != Known_Stock_SHA &&
             !Scope_Authorized))
        {
            throw std::runtime_error("Known Snapshot Or Firmware SHA-256 Gate Failed.");
        }

        if (Loaded_Data.Firmware_Hash == Known_Minimal_SHA || Scope_Authorized)
        {
            const auto Recovery = IAP::Read_Binary(Recovery_Path, IAP::App_Capacity);
            if (Recovery.size() != 751232 || SHA256_Text(Recovery) != Known_Stock_SHA)
            {
                throw std::runtime_error("Valid Original Factory Recovery Image Is Required Before A Custom Upload.");
            }

            Write_Log(L"Original Stock V1.2.0 Recovery Image Verified By SHA-256.");
        }

        if (Scope_Authorized)
        {
            // Retest Availability Of The Exact Local Minimal Rollback Before Any Wire Write
            if (Known_Calibration_Firmware().empty())
            {
                throw std::runtime_error("Verified Minimal Rollback BIN Missing Or Changed.");
            }

            Write_Log(L"Full Scope Preflight And Minimal Rollback Image Verified.");
        }

        const auto Plan = IAP::Simulate(Loaded_Data.Snapshot, Loaded_Data.Firmware);
        if (!IAP::Validate_Physical_Plan(Loaded_Data.Snapshot, Loaded_Data.Firmware, Plan))
        {
            throw std::runtime_error("Physical Transfer Plan Invalid.");
        }

        Write_Log(L"OPERATOR CONFIRMED Physical Application Upload. Firmware SHA256: " + Loaded_Data.Firmware_Hash);
        Write_Log(L"Do Not Unplug USB Or Press Buttons While Write Commands Are In Progress.");
        Record_Write(Elite::Manager::Write_Stage::Authorized, Operation, Loaded_Data.Firmware_Hash);
        const auto Start_Write = [&]()
        {
            if (Begin_Write)
            {
                Begin_Write();
            }

            // No Command Is Sent When This Step Cannot Be Saved
            Record_Write(Elite::Manager::Write_Stage::First_Command_Next, Operation, Loaded_Data.Firmware_Hash);
            Write_Started = true;
        };

        const auto Result = Device::Upload_IAP(Loaded_Data.Target, Loaded_Data.Snapshot, Loaded_Data.Firmware, Plan,
                                               Write_Log, Show_Progress, Retry_Lock, Start_Write);
        Outcome = Result.Volume_Lock_Unavailable && !Result.Write_Attempted ? Transfer_Outcome::Volume_Busy_No_Write
                  : Result.All_Commands_Acknowledged                        ? Transfer_Outcome::Sent
                  : Result.Final_Command_Uncertain                          ? Transfer_Outcome::Final_Uncertain
                                                                            : Transfer_Outcome::Stopped;

        Report << "Firmware write commands attempted: " << (Result.Write_Attempted ? "YES" : "NO") << "\n"
               << "Volume lock unavailable: " << (Result.Volume_Lock_Unavailable ? "YES" : "NO") << "\n"
               << "Volume lock attempts: " << Result.Lock_Attempts << "\n";
        if (Result.Volume_Lock_Unavailable)
        {
            Report << "Windows volume lock error: " << Result.Lock_Error << "\n";
        }

        Report << "Acknowledged sectors: " << Result.Acknowledged_Sectors << " / " << Plan.Proposed_Order.size() << "\n"
               << "All commands acknowledged: " << (Result.All_Commands_Acknowledged ? "YES" : "NO") << "\n"
               << "Last command uncertain: " << (Result.Final_Command_Uncertain ? "YES" : "NO") << "\n"
               << "MCU firmware readback: NOT PERFORMED / installation unverified\n";
        Write_Log(Result.Volume_Lock_Unavailable ? L"WINDOWS VOLUME BUSY - NO FIRMWARE WRITE COMMANDS ATTEMPTED."
                  : Result.All_Commands_Acknowledged
                      ? L"Transfer Sent. Wait For The Meter To Finish And Power Off/Reboot."
                      : L"Upload Stopped Or Final Reply Was Lost. Review The Log; Do Not Automatically Retry.");
    }
    catch (const std::exception& Exception)
    {
        Report << "Preflight/transfer exception: " << Exception.what()
               << "\nInstallation unverified; inspect detailed log.\n";
        Write_Log(L"UPLOAD STOP: " + Wide_Text(Exception.what()) + L". Do Not Automatically Retry.");
    }

    Record_Write_Result(!Write_Started                      ? Elite::Manager::Write_Stage::Not_Written
                        : Outcome == Transfer_Outcome::Sent ? Elite::Manager::Write_Stage::Sent
                        : Outcome == Transfer_Outcome::Final_Uncertain
                            ? Elite::Manager::Write_Stage::Final_Reply_Uncertain
                            : Elite::Manager::Write_Stage::Stopped,
                        Operation, Loaded_Data.Firmware_Hash);

    const auto Result_Path = Session.Folder / L"Physical_Upload_Result.txt";
    Write_Text(Result_Path, Report.str());
    Add_Report(Result_Path);
    Loaded_Data.Target = {};
    if (Export_Now)
    {
        Export_ZIP();
    }

    return Outcome;
}

// Private Calibration Backup And Actual MCU Application Verification
// Read Calibration Twice, Save And Verify The Private Backup, Then Check Actual MCU Application Bytes
bool Backup_And_Verify(const fs::path& Expected_Path, bool Is_New_Session = true,
                       const std::wstring& Expected_Hash = Known_Minimal_SHA, bool Require_Scope_Baseline = false,
                       const std::wstring& Report_Name = L"HID_Verification_Result.txt")
{
    IAP::Byte_Array Expected;
    if (!Expected_Path.empty())
    {
        Expected = IAP::Read_Binary(Expected_Path, IAP::App_Capacity);
        if (Expected.size() != 754312 || (Expected_Hash != Known_Minimal_SHA && Expected_Hash != Known_Scope_SHA) ||
            SHA256_Text(Expected) != Expected_Hash)
        {
            throw std::runtime_error("Selected Local Firmware Does Not Match The Required Known Image.");
        }
    }

    if (Is_New_Session)
    {
        New_Session(L"HID Verification");
    }

    // Require Matching Independent Storage/USB Enumeration And HID Descriptor Evidence
    const auto Evidence = Device::Probe_USB(Write_Log);
    const auto Serial = Guide::Unique_Serial(Evidence);
    const auto HID_Serial = Elite::HID::Probe_Stock_Link(Write_Log);
    if (Guide::Classify(Evidence) != Guide::USB_Mode::HID_Candidate || Serial.empty() || Serial != HID_Serial)
    {
        throw std::runtime_error("No Unique Matching HID Instrument Detected.");
    }

    Bind_Session(Serial);
    Loaded_Data.Snapshot.clear();
    Loaded_Data.Target = {};
    const auto Report_Path = Session.Folder / Report_Name;
    std::ostringstream Report;
    Report << "Target serial: " << UTF8_Text(Session.Serial) << "\nReadback expected SHA256: "
           << (Expected_Hash.empty() ? "Known minimal or full scope" : UTF8_Text(Expected_Hash)) << "\n"
           << "Verification method: "
           << (Expected_Hash.empty() ? "known SHA-256 plus matching local BIN when available"
                                     : (Expected.empty() ? "known size and SHA-256"
                                                         : "known SHA-256 and byte-for-byte local BIN comparison"))
           << "\n";
    bool Application_Matches = false;
    bool Scope_Baseline_Matches = false;
    try
    {
        Elite::HID::Read_Stock_Link(
            Session.Serial, 754312, Write_Log, Show_Progress,
            [&](const IAP::Byte_Array& Calibration)
            {
                if (Calibration.size() != 4096)
                {
                    throw std::runtime_error("Unexpected Calibration Read Size.");
                }

                // Keep Calibration In A Private Per-Serial Folder And Outside The Export List
                const auto Private_Folder = Program_Paths.Diagnostics_Root / Session.Serial / L"Calibration";
                Validate_Output_Folder(Private_Folder);
                fs::create_directories(Private_Folder);
                const auto Private_Path =
                    Private_Folder / (L"Calibration_" + Session.Serial + L"_" + Stamp_Text() + L".bin");
                if (fs::exists(Private_Path))
                {
                    throw std::runtime_error("Calibration Backup Already Exists.");
                }

                // Compare The Calibration Table With The Latest Same-Serial Backup, If Available
                fs::path Previous;
                std::error_code Error_Code;
                for (fs::directory_iterator
                         Item(Private_Folder, fs::directory_options::skip_permission_denied, Error_Code),
                     End;
                     !Error_Code && Item != End; Item.increment(Error_Code))
                {
                    const auto Name = Item->path().filename().wstring();
                    if (Name.rfind(L"Calibration_" + Session.Serial + L"_", 0) == 0 &&
                        Item->path().extension() == L".bin" && Item->is_regular_file(Error_Code) &&
                        !Item->is_symlink(Error_Code))
                    {
                        if (Previous.empty() || Item->path().filename() > Previous.filename())
                        {
                            Previous = Item->path();
                        }
                    }
                }

                if (!Previous.empty())
                {
                    try
                    {
                        const auto Prior = IAP::Read_Binary(Previous, 4096);
                        if (Prior.size() == 4096)
                        {
                            const bool Table_Matches = std::equal(Calibration.begin() + 0x38,
                                                                  Calibration.begin() + 0x130, Prior.begin() + 0x38);
                            Report << "Previous same-serial calibration backup: " << Previous.filename().u8string()
                                   << "\n"
                                   << "Calibration table compared with previous backup: "
                                   << (Table_Matches ? "MATCH" : "DIFFERS") << "\n";
                            if (!Table_Matches)
                            {
                                Write_Log(L"WARNING: Calibration Table Differs From A Previous Backup For This Serial. "
                                          L"Review Before Measurement Use; Never Automatically Restore.");
                            }
                        }
                        else
                        {
                            Report << "Previous calibration comparison: invalid prior backup size.\n";
                        }
                    }
                    catch (const std::exception&)
                    {
                        Report << "Previous calibration comparison unavailable.\n";
                    }
                }
                else
                {
                    Report << "Previous calibration comparison: first backup for this serial in this program.\n";
                }

                // Verify The Actual Saved Local File In Addition To Matching Device Reads
                IAP::Write_Binary(Private_Path, Calibration);
                if (IAP::Read_Binary(Private_Path, 4096) != Calibration)
                {
                    throw std::runtime_error(
                        "Saved Calibration File Readback Failed. Preserve The File And Inspect The Log.");
                }

                const IAP::Byte_Array Table(Calibration.begin() + 0x38, Calibration.begin() + 0x130);
                const auto Non_FF =
                    std::count_if(Table.begin(), Table.end(), [](auto Byte_Value) { return Byte_Value != 0xff; });
                Scope_Baseline_Matches =
                    Guide::Scope_Baseline_Matches(Session.Serial, SHA256_Text(Table), static_cast<std::size_t>(Non_FF));
                if (Session.Serial == Guide::Full_Scope_Serial)
                {
                    Report << "Original same-unit scope qualification calibration baseline: "
                           << (Scope_Baseline_Matches ? "MATCH" : "DIFFERS") << "\n";
                }

                Report << "Calibration read twice and saved file readback: MATCH; bytes: " << Calibration.size() << "\n"
                       << "Whole 4 KB SHA256: " << UTF8_Text(SHA256_Text(Calibration)) << "\n"
                       << "Calibration table SHA256: " << UTF8_Text(SHA256_Text(Table)) << "\n"
                       << "Table non-FF bytes: " << Non_FF << " / " << Table.size() << "\n"
                       << "Private local backup: " << Private_Path.filename().u8string() << "\n"
                       << "Calibration backup not included in ZIP; not evidence of factory accuracy.\n";
                Write_Log(L"Two Identical 4 KB Calibration Reads Saved Privately: " + Private_Path.wstring());
                if (Non_FF == 0)
                {
                    Write_Log(
                        L"WARNING: Reported Calibration Table Is All FF; Do Not Use The Instrument For Measurements.");
                }
            },
            [&](const IAP::Byte_Array& Application)
            {
                // Reading Actual MCU Flash Is The Only Application Verification Used Here
                const auto Digest = SHA256_Text(Application);
                const bool Recognized = Digest == Known_Minimal_SHA || Digest == Known_Scope_SHA;
                const bool Hash_Matches =
                    Application.size() == 754312 && Recognized && (Expected_Hash.empty() || Digest == Expected_Hash);

                // For A General Check Select The Matching Local BIN Only After Reading The Actual Hash
                if (Expected_Hash.empty() && Hash_Matches)
                {
                    const auto Local_Path =
                        Digest == Known_Scope_SHA ? Known_Scope_Firmware() : Known_Calibration_Firmware();
                    if (!Local_Path.empty())
                    {
                        Expected = IAP::Read_Binary(Local_Path, IAP::App_Capacity);
                        if (SHA256_Text(Expected) != Digest)
                        {
                            throw std::runtime_error("Known Local BIN Changed During Verification.");
                        }
                    }
                }

                const bool Requires_Baseline = Require_Scope_Baseline || Digest == Known_Scope_SHA;
                Application_Matches = Hash_Matches && (Expected.empty() || Application == Expected) &&
                                      (!Requires_Baseline || Scope_Baseline_Matches);

                Report << "Calibration baseline required: " << (Requires_Baseline ? "YES" : "NO") << "\n";
                if (Requires_Baseline && !Scope_Baseline_Matches)
                {
                    Write_Log(L"SCOPE QUALIFICATION STOP: Original Same-Unit Calibration Baseline Does Not Match.");
                }

                Report << "Recognized application: "
                       << (Digest == Known_Scope_SHA     ? "Full Scope"
                           : Digest == Known_Minimal_SHA ? "Minimal Link"
                                                         : "Unknown")
                       << "\n";
                Report << "Actual application SHA256: " << UTF8_Text(Digest) << "\n"
                       << "Known SHA-256 comparison: " << (Hash_Matches ? "MATCH" : "DIFFERS") << "\n"
                       << "Application byte-for-byte comparison: "
                       << (Expected.empty() ? "NOT PERFORMED (local BIN unavailable)"
                                            : (Application == Expected ? "MATCH" : "DIFFERS"))
                       << "\n";
                if (Application_Matches)
                {
                    Write_Log(Digest == Known_Scope_SHA ? L"Verified Full Scope Firmware."
                                                        : L"Verified Minimal Link Firmware.");
                }

                Write_Log(
                    Application_Matches
                        ? L"ACTUAL MCU APPLICATION FLASH AND REQUIRED CHECKS MATCH."
                        : L"FIRMWARE OR REQUIRED CALIBRATION CHECK DID NOT PASS; Stop Testing On Live Equipment.");
            });
    }
    catch (const std::exception& Exception)
    {
        Application_Matches = false;
        Report << "HID operation stopped: " << Exception.what() << "\n";
        Write_Log(L"HID STOP: " + Wide_Text(Exception.what()));
    }

    // A Read Back Settles An Earlier Write Of The Same Meter. Without One There Is Nothing To Record
    if (const auto Open = Firmware_Journal().Find_Unverified(UTF8_Text(Session.Serial)))
    {
        Record_Write_Result(Application_Matches ? Elite::Manager::Write_Stage::Verified
                                                : Elite::Manager::Write_Stage::Not_Verified,
                            Open->Operation, Wide_Text(Open->Firmware_SHA));
    }

    Report << "Firmware verification: " << (Application_Matches ? "MATCH" : "NOT VERIFIED") << "\n";
    Write_Text(Report_Path, Report.str());
    Add_Report(Report_Path);
    if (Application_Matches)
    {
        const auto Record = Program_Paths.Diagnostics_Root / Session.Serial / (L"Verified_" + Stamp_Text() + L".txt");
        Write_Text(Record, Report.str());
    }

    if (Is_New_Session)
    {
        Export_ZIP();
    }

    return Application_Matches;
}

// Guided Workflow Messages, Identity Polling And Same-Serial History
// Publish A Workflow Instruction And Wait-State Flag, Then Record It In The Log
void Set_Guide(const std::wstring& Text, bool Waiting = false)
{
    Guide_State_Message State{Elite::Manager::Title_Text(Text), Session.Serial, Waiting};
    SendMessageW(Main_Controls.Window, Message_Guide_State, 0, reinterpret_cast<LPARAM>(&State));
    Write_Log(L"GUIDED: " + Text);
}

// Ask The Operator For Explicit Confirmation On The GUI Thread; No Is The Default
bool Confirm_Guide(const std::wstring& Text)
{
    return SendMessageW(Main_Controls.Window, Message_Guide_Confirm, 0, reinterpret_cast<LPARAM>(&Text)) == IDYES;
}

// Pause The Read-Only Workflow Until The Operator Is Ready To Continue
bool Confirm_Scope_Ready(const std::wstring& Text)
{
    return SendMessageW(Main_Controls.Window, Message_Scope_Ready, 0, reinterpret_cast<LPARAM>(&Text)) == IDYES;
}

// Combines USB Enumeration Evidence With The Currently Established Instrument Serial
struct Probe_Result
{
    Guide::USB_Mode Mode;
    std::wstring Evidence;
    std::wstring Serial;
    std::set<std::wstring> Serials;
};

// Classify USB Evidence And Validate Matching HID Descriptors When A Candidate Appears
Probe_Result Probe_Meter()
{
    std::wstring Details;
    const auto Collect = [&](const std::wstring& Line) { Details += Line + L"\n"; };

    auto Evidence = Device::Probe_USB(Collect);
    const auto Serial = Guide::Unique_Serial(Evidence);
    if (Evidence.HID_Candidate && !Serial.empty() && Guide::Classify(Evidence) == Guide::USB_Mode::HID_Candidate)
    {
        const auto HID_Serial = Elite::HID::Probe_Stock_Link(Collect);
        if (!HID_Serial.empty() && HID_Serial != Serial)
        {
            Evidence.Identity_Uncertain = true;
            Details += L"HID descriptor and USB root serial differ.\n";
        }
        else
        {
            Evidence.HID_Ready = !HID_Serial.empty();
        }
    }

    return {Guide::Classify(Evidence), Details, Guide::Unique_Serial(Evidence), Evidence.Serials};
}

// Append USB Evidence To The Current Session, Including Its Identity And Mode
void Save_USB_Observation(const Probe_Result& Observation)
{
    const auto Path = Session.Folder / L"USB_Observations.txt";
    const auto Message = L"[" + Stamp_Text(false) + L"] " + Guide::Describe(Observation.Mode) + L" | serial: " +
                         (Observation.Serial.empty() ? L"unconfirmed" : Observation.Serial) + L"\n" +
                         Observation.Evidence + L"\n";
    std::ofstream Stream(Path, std::ios::binary | std::ios::app);
    Stream << UTF8_Text(Message);
    Stream.close();
    if (!Stream)
    {
        throw std::runtime_error("USB Observation Write Failed.");
    }

    Add_Report(Path);
    Write_Log(L"USB: " + std::wstring(Guide::Describe(Observation.Mode)) + L" | serial: " +
              (Observation.Serial.empty() ? L"unconfirmed" : Observation.Serial));
    if (!Observation.Evidence.empty())
    {
        Write_Log(Observation.Evidence);
    }
}

// Reject Any Observed Serial That Differs From The Bound Serial; Mode Checks Are Separate
void Enforce_Bound_Identity(const Probe_Result& Observation)
{
    if (Session.Serial.empty())
    {
        return;
    }

    for (const auto& Observed : Observation.Serials)
    {
        if (Observed != Session.Serial)
        {
            throw std::runtime_error("A Different Instrument Appeared. Workflow Stopped; Never Automatically Transfer "
                                     "Or Back Up Another Serial.");
        }
    }
}

// Poll For A Requested USB Mode With A Bounded Timeout And Cancellation Support
bool Wait_For_Mode(Guide::USB_Mode Expected, unsigned Seconds, const std::wstring& Instruction,
                   bool Allow_HID_Ready = false, bool Allow_IAP = false)
{
    Workflow.Cancel_Requested = false;
    Set_Guide(Instruction, true);
    Probe_Result Previous{Guide::USB_Mode::Enumeration_Error, L"", L"", {}};
    const auto Until = std::chrono::steady_clock::now() + std::chrono::seconds(Seconds);
    bool First = true;
    const auto Matches = [&](const Probe_Result& Item)
    {
        if (Item.Mode != Expected && !(Allow_HID_Ready && Item.Mode == Guide::USB_Mode::HID_Ready) &&
            !(Allow_IAP && Item.Mode == Guide::USB_Mode::IAP))
        {
            return false;
        }

        return Item.Mode == Guide::USB_Mode::Not_Enumerated
                   ? Item.Serials.empty()
                   : (!Item.Serial.empty() && (Session.Serial.empty() || Session.Serial == Item.Serial));
    };

    while (!Workflow.Cancel_Requested && std::chrono::steady_clock::now() < Until)
    {
        const auto Observation = Probe_Meter();
        if (First || Observation.Mode != Previous.Mode || Observation.Evidence != Previous.Evidence ||
            Observation.Serial != Previous.Serial)
        {
            Save_USB_Observation(Observation);
            Previous = Observation;
            First = false;
            Set_Guide(Instruction + L"\nUSB: " + Guide::Describe(Observation.Mode) + L" | Serial: " +
                          (Observation.Serial.empty() ? L"Not Confirmed" : Observation.Serial),
                      true);
        }

        Enforce_Bound_Identity(Observation);
        if (Matches(Observation))
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(700));
            const auto Stable = Probe_Meter();
            Enforce_Bound_Identity(Stable);
            if (!Workflow.Cancel_Requested && Matches(Stable) && Stable.Serial == Observation.Serial)
            {
                if (!Stable.Serial.empty())
                {
                    Bind_Session(Stable.Serial);
                }

                Save_USB_Observation(Stable);
                Set_Guide(L"Detected: " + std::wstring(Guide::Describe(Stable.Mode)));
                return true;
            }
        }

        const auto Remaining =
            std::chrono::duration_cast<std::chrono::seconds>(Until - std::chrono::steady_clock::now()).count();
        Show_Progress(Seconds - static_cast<unsigned>(std::max<long long>(0, Remaining)), Seconds);
        std::this_thread::sleep_for(std::chrono::milliseconds(900));
    }

    Set_Guide(Workflow.Cancel_Requested ? L"Wait Cancelled. Saving All Available Diagnostics."
                                        : L"USB Detection Timed Out. Saving All Available Diagnostics.");
    return false;
}

// A Previously Saved Upload Report Or Stored ZIP Considered For Same-Unit History
struct History_Candidate
{
    fs::path Path;
    bool ZIP = false;
    fs::file_time_type Modified;
};

// Include Recent, Same-Serial Upload Evidence From The Local Diagnostic Folders Only
void Collect_Previous_Uploads()
{
    if (Session.Serial.empty())
    {
        return;
    }

    // Read Only Previously Produced FNIRSI Reports - No Deletion, Move, Or Whole-Disk Scan
    // Search Only The Project's Diagnostic And ZIP Directories, Including
    // Explicitly Organized Historical Records - Never Scan All Downloads
    const std::vector<fs::path> Roots{Program_Paths.Diagnostics_Root / Session.Serial,
                                      Program_Paths.ZIP_Root / Session.Serial,
                                      Program_Paths.Diagnostics_Root,
                                      Program_Paths.ZIP_Root,
                                      Program_Paths.Diagnostics_Root / L"Legacy",
                                      Program_Paths.Diagnostics_Root / L"Legacy" / L"Firmware Manager"};
    std::set<fs::path> Seen;
    std::vector<History_Candidate> Candidates;
    std::ostringstream Index;
    for (const auto& Root : Roots)
    {
        std::error_code Error_Code;
        if (Root.empty() || !fs::is_directory(Root, Error_Code))
        {
            continue;
        }

        auto Canonical = fs::weakly_canonical(Root, Error_Code);
        if (Error_Code || !Seen.insert(Canonical).second)
        {
            continue;
        }

        Index << "Searched: " << Root.u8string() << "\n";
        for (fs::directory_iterator Item(Root, fs::directory_options::skip_permission_denied, Error_Code), End;
             !Error_Code && Item != End; Item.increment(Error_Code))
        {
            const auto Path = Item->path();
            const auto Name = Path.filename().wstring();
            if (!Elite::Session_Names::Is_Session_Name(Name, L"IAP Diagnostics") &&
                !Elite::Session_Names::Is_Session_Name(Name, L"Guided Update") &&
                !Elite::Session_Names::Is_Session_Name(Name, L"Commission"))
            {
                continue;
            }

            if (Item->is_symlink(Error_Code) || Error_Code)
            {
                continue;
            }

            const bool ZIP_Path = Item->is_regular_file(Error_Code) && Path.extension() == L".zip";
            const bool Folder =
                Item->is_directory(Error_Code) && fs::is_regular_file(Path / L"Physical_Upload_Result.txt", Error_Code);
            if (!ZIP_Path && !Folder)
            {
                Error_Code.clear();
                continue;
            }

            auto Modified = Item->last_write_time(Error_Code);
            if (Error_Code)
            {
                Error_Code.clear();
                continue;
            }

            Candidates.push_back({Path, ZIP_Path, Modified});
        }
    }

    std::sort(Candidates.begin(), Candidates.end(),
              [](const auto& First, const auto& Second) { return First.Modified > Second.Modified; });
    unsigned Count = 0;
    unsigned Examined = 0;
    std::set<std::wstring> Included;
    auto Read_Report = [](const fs::path& Path, IAP::Byte_Array& Result)
    {
        if (fs::is_regular_file(Path))
        {
            Result = IAP::Read_Binary(Path, 1024 * 1024);
            return true;
        }

        return false;
    };

    for (const auto& Candidate : Candidates)
    {
        if (Count >= 3 || Examined++ >= 40)
        {
            break;
        }

        try
        {
            IAP::Byte_Array Report;
            IAP::Byte_Array Log_Contents;
            IAP::Byte_Array Archive;
            bool Available = false;
            if (Candidate.ZIP)
            {
                Archive = IAP::Read_Binary(Candidate.Path, 16 * 1024 * 1024);
                Available = Guide::Read_Stored_Report(Archive, "Physical_Upload_Result.txt", Report);
                Guide::Read_Stored_Report(Archive, "Diagnostic_Log.txt", Log_Contents);
            }
            else
            {
                Available = Read_Report(Candidate.Path / L"Physical_Upload_Result.txt", Report);
                if (!Read_Report(Candidate.Path / L"Diagnostic_Log.txt", Log_Contents))
                {
                    if (!Read_Report(Program_Paths.Logs_Root / Session.Serial / Candidate.Path.filename() /
                                         L"Diagnostic_Log.txt",
                                     Log_Contents))
                    {
                        Read_Report(Program_Paths.Logs_Root / Candidate.Path.filename() / L"Diagnostic_Log.txt",
                                    Log_Contents);
                    }
                }
            }

            if (!Available || !Guide::Report_Belongs_To_Serial(Report, Session.Serial))
            {
                continue;
            }

            // The Directory And Its Exported ZIP Often Contain The Same Report
            // Prefer The Newest Copy, Never Include Duplicate Results With The Same Log
            const auto Key =
                SHA256_Text(Report) + L":" + (Log_Contents.empty() ? L"NO_LOG" : SHA256_Text(Log_Contents));
            if (!Included.insert(Key).second)
            {
                continue;
            }

            const auto Base = L"Previous_Upload_" + std::to_wstring(++Count);
            auto Result_Path = Session.Folder / (Base + L"_Result.txt");
            IAP::Write_Binary(Result_Path, Report);
            Add_Report(Result_Path);
            if (!Log_Contents.empty())
            {
                auto Log_Path = Session.Folder / (Base + L"_Log.txt");
                IAP::Write_Binary(Log_Path, Log_Contents);
                Add_Report(Log_Path);
            }

            Index << "Previous upload " << Count << ": " << Candidate.Path.u8string() << "\n";
        }
        catch (const std::exception& Exception)
        {
            Index << "Could not inspect " << Candidate.Path.u8string() << ": " << Exception.what() << "\n";
        }
    }

    Index << "Previous physical upload reports collected: " << Count << "\n";
    if (!Count)
    {
        Index << "No prior physical-upload result located for this exact serial. Previous flash status remains "
                 "unknown.\n";
    }

    const auto Path = Session.Folder / L"Previous_Upload_Index.txt";
    Write_Text(Path, Index.str());
    Add_Report(Path);
    Write_Log(L"Previous Physical Upload Reports Included: " + std::to_wstring(Count));
}

// Save The Final Guided Result And Export The Available Diagnostic Evidence
void Finish_Guided(const std::wstring& Result)
{
    Set_Guide(Result);
    const auto Path = Session.Folder / L"Guided_Result.txt";
    Write_Text(Path, UTF8_Text(Result) + "\n");
    Add_Report(Path);
    Export_ZIP();
}

// Record The Operator Confirmation Required Before A Physical Write
void Record_Compatibility_Confirmation()
{
    if (!Guide::Is_Valid_Serial(Session.Serial) || Loaded_Data.Target.Serial_Number != Session.Serial)
    {
        throw std::runtime_error("Compatibility Confirmation Requires A Validated Bound IAP Target.");
    }

    const auto Report = Session.Folder / L"Compatibility_Confirmation.txt";
    Write_Text(
        Report,
        "Target serial: " + UTF8_Text(Session.Serial) +
            "\nOperator confirmed FNIRSI 2C53T model and compatible V1.2.0 firmware family.\nOperator confirmed the "
            "physical application write.\nIAP baseline and exact firmware hashes passed.\nHardware/board revision "
            "cannot be proven by USB identifiers; operator attestation is not a hardware qualification.\n");
    Add_Report(Report);
    Workflow.Compatibility_Confirmed = true;
    Write_Log(
        L"Operator Confirmed The Identified Meter And Model/Version Compatibility; One Physical Upload Authorized.");
}

// Request One Exact Local Firmware File Through The Main Window
fs::path Request_Firmware_File(bool Stock, bool Scope = false)
{
    Firmware_Selection Selection{Stock, {}, Scope};
    SendMessageW(Main_Controls.Window, Message_Pick_Firmware, 0, reinterpret_cast<LPARAM>(&Selection));
    return Selection.Path;
}

// Validate The Selected File And Cache It Locally Without Replacing A Different Image
fs::path Cache_Verified_Firmware(const fs::path& Input, bool Stock, bool Scope = false)
{
    if (Input.empty())
    {
        throw std::runtime_error("Firmware Selection Cancelled.");
    }

    const auto Bytes = IAP::Read_Binary(Input, IAP::App_Capacity);
    const auto Expected_Hash = Scope ? Known_Scope_SHA : (Stock ? Known_Stock_SHA : Known_Minimal_SHA);
    const auto Expected_Size = Stock ? 751232u : 754312u;
    if (Bytes.size() != Expected_Size || SHA256_Text(Bytes) != Expected_Hash || !IAP::Inspect_Firmware(Bytes).Valid)
    {
        throw std::runtime_error("Selected BIN Is Not The Exact Compatible Firmware Image. No Firmware Written.");
    }

    const auto Destination = Program_Paths.Firmware_Root /
                             (Scope ? L"APP_2C53T_V1.2.0_link_scope.bin"
                                    : (Stock ? L"APP_2C53T_V1.2.0_251015.bin" : L"APP_2C53T_V1.2.0_link_caldump.bin"));
    Validate_Output_Folder(Program_Paths.Firmware_Root);
    if (fs::exists(Destination))
    {
        if (IAP::Read_Binary(Destination, IAP::App_Capacity) != Bytes)
        {
            throw std::runtime_error("A Different BIN Already Exists In The Program Firmware Folder. Move It Elsewhere "
                                     "Before Importing; It Was Not Overwritten.");
        }
    }
    else
    {
        const auto Temporary =
            Program_Paths.Firmware_Root / (Destination.filename().wstring() + L".tmp_" + Stamp_Text());
        IAP::Write_Binary(Temporary, Bytes);
        if (IAP::Read_Binary(Temporary, IAP::App_Capacity) != Bytes)
        {
            throw std::runtime_error("Firmware Cache Readback Failed.");
        }

        fs::rename(Temporary, Destination);
    }

    Write_Log(L"Verified Local Firmware: " + Destination.wstring() + L" | SHA-256 " + Expected_Hash);
    return Destination;
}

// Operator-Facing Guided State Machines
// Run The Read-Only Three-Step Check For A Meter Running The Supported USB-Link Patch
void Guided_Check()
{
    New_Session(L"Guided Check");
    Loaded_Data.Snapshot.clear();
    Loaded_Data.Target = {};
    try
    {
        Set_Guide(L"STEP 1 OF 3 - CONNECT. Disconnect All Test Leads. Connect Only One Instrument, Power ON Normally, "
                  L"Select Oscilloscope Or Meter, USB Sharing OFF.");
        const auto Initial = Probe_Meter();
        Save_USB_Observation(Initial);
        if (!Initial.Serial.empty() && Initial.Mode != Guide::USB_Mode::Conflict)
        {
            Bind_Session(Initial.Serial);
        }

        const auto Instruction = Initial.Mode == Guide::USB_Mode::HID_Ready
                                     ? L"STEP 1 OF 3 - Validating detected HID. Keep the instrument connected."
                                     : L"STEP 1 OF 3 - ON METER: if in Firmware Upgrade, wait until programming is "
                                       L"finished. Unplug USB, power OFF, power ON normally, select scope/meter, USB "
                                       L"Sharing OFF, reconnect USB. Waiting automatically (90 s).";
        if (!Wait_For_Mode(Guide::USB_Mode::HID_Ready, 90, Instruction))
        {
            if (!Session.Serial.empty())
            {
                Collect_Previous_Uploads();
            }

            Finish_Guided(L"CHECK COMPLETE - NO VALIDATED HID. No firmware written. Diagnostic ZIP saved. For a "
                          L"verified compatible factory meter use COMMISSION NEW 2C53T.");
            return;
        }

        Collect_Previous_Uploads();
        Set_Guide(L"STEP 2 OF 3 - BACKUP AND VERIFY. Leave Meter In The Same Mode. Reading Calibration Twice, Then "
                  L"Verifying MCU Firmware (About 40 Seconds On The Tested Unit).");
        const bool Verified = Backup_And_Verify({}, false, L"");
        Finish_Guided(Verified
                          ? L"STEP 3 OF 3 - SUCCESS: firmware matches expected image. Calibration saved for this "
                            L"serial. ZIP ready. Measurement accuracy still requires independent validation."
                          : L"STEP 3 OF 3 - NOT VERIFIED: HID detected, but verification did not pass. No firmware "
                            L"written. Send this ZIP.");
    }
    catch (const std::exception& Exception)
    {
        Write_Log(L"Guided Diagnostic Exception: " + Wide_Text(Exception.what()));
        Finish_Guided(L"CHECK STOPPED: " + Wide_Text(Exception.what()) +
                      L". Send the diagnostic ZIP. No firmware was written.");
    }
}

// Run The Seven-Step Commissioning Workflow, Or Verify An Already Modified Meter
// Compatibility, Live Capture, Explicit Confirmation And Readback Are Separate Stages
void Guided_Update()
{
    New_Session(L"Commission");
    Loaded_Data.Snapshot.clear();
    Loaded_Data.Target = {};
    try
    {
        Set_Guide(L"STEP 1 OF 7 - IDENTIFY. Connect Only ONE Meter. Checking Whether Custom USB Is Already Installed.");
        const auto Initial = Probe_Meter();
        Save_USB_Observation(Initial);
        if (Initial.Mode == Guide::USB_Mode::Multiple_Instruments || Initial.Mode == Guide::USB_Mode::Conflict ||
            Initial.Mode == Guide::USB_Mode::Identity_Uncertain || Initial.Mode == Guide::USB_Mode::Enumeration_Error ||
            Initial.Mode == Guide::USB_Mode::HID_Candidate)
        {
            throw std::runtime_error(
                "Cannot Uniquely Identify A Compatible Target. Disconnect Other Instruments And Run Again.");
        }

        if (!Initial.Serial.empty())
        {
            Bind_Session(Initial.Serial);
        }

        // Already Modified: Do A Read-Only Check Instead Of Reflashing The Instrument
        if (Initial.Mode == Guide::USB_Mode::HID_Ready)
        {
            if (!Wait_For_Mode(Guide::USB_Mode::HID_Ready, 10,
                               L"Already Modified: Validating Existing HID, No Reflash."))
            {
                throw std::runtime_error("Existing HID Disappeared.");
            }

            Collect_Previous_Uploads();
            Set_Guide(L"ALREADY MODIFIED - No Need To Flash. Backing Up Calibration And Verifying Existing Firmware.");
            const bool Verified = Backup_And_Verify({}, false, L"");
            Finish_Guided(
                Verified
                    ? L"SUCCESS - Existing custom firmware verified. Calibration saved. No firmware written. ZIP ready."
                    : L"CHECK STOPPED - Custom HID present but firmware not verified. No firmware written; send ZIP.");
            return;
        }

        Set_Guide(L"STEP 1 OF 7 - COMPATIBILITY. Check The Model Label And Original Firmware Version On The Meter's "
                  L"Normal Settings/About Screen. Only FNIRSI 2C53T / V1.2.0 Is Supported.");
        if (!Confirm_Guide(
                L"Confirm This Meter Is A FNIRSI 2C53T Running The Compatible Original V1.2.0 Firmware Family, With No "
                L"Known Incompatible Hardware Revision. If The Meter Is In Upgrade Mode And You Have Not Checked Its "
                L"Version, Select No, Boot Normally And Check First.\n\nThe USB Bootloader Does NOT Prove Board Or "
                L"Firmware Compatibility. If Unsure, Select No. Disconnect ALL Measurement Leads And Charge The "
                L"Battery.\n\nContinue To Read-only Preparation?"))
        {
            Finish_Guided(L"COMMISSION CANCELLED - Compatibility not confirmed. Nothing written. ZIP saved.");
            return;
        }

        // Cache Both Exact Firmware Files Before Allowing The Custom Update
        Set_Guide(L"STEP 2 OF 7 - FIRMWARE FILES. Checking And Caching Exact Patched And Factory Recovery BINs In The "
                  L"Program Firmware Folder.");
        auto Minimal = Known_Calibration_Firmware();
        if (Minimal.empty())
        {
            Minimal = Request_Firmware_File(false);
        }

        const auto Firmware = Cache_Verified_Firmware(Minimal, false);
        auto Original = Stock_Recovery_Path();
        if (Original.empty())
        {
            Original = Request_Firmware_File(true);
        }

        const auto Recovery = Cache_Verified_Firmware(Original, true);
        Loaded_Data.Firmware_Path = Firmware;
        Save_Settings();
        const auto Ready = Probe_Meter();
        Save_USB_Observation(Ready);
        Enforce_Bound_Identity(Ready);
        const auto Boot_Instruction =
            Ready.Mode == Guide::USB_Mode::IAP
                ? L"STEP 3 OF 7 - IAP DETECTED. Leave the meter connected. Rechecking identity."
                : L"STEP 3 OF 7 - ON METER: Unplug USB. Power OFF. Hold MENU + POWER until Firmware Upgrade appears. "
                  L"Release both buttons, then connect USB. Waiting automatically (90 s).";
        if (!Wait_For_Mode(Guide::USB_Mode::IAP, 90, Boot_Instruction))
        {
            Finish_Guided(L"COMMISSION STOPPED - IAP not detected or wait cancelled. No firmware written. ZIP ready.");
            return;
        }

        Collect_Previous_Uploads();

        // Read The Live IAP Disk And Build The Canonical Plan Without Device Writes
        Set_Guide(L"STEP 4 OF 7 - PREFLIGHT. Capturing The Virtual Bootloader Disk And Comparing It To The Known "
                  L"Compatible Layout. No Firmware Written.");
        Prepare_Calibration_Plan(Firmware, false);
        if (!Workflow.Plan_Ready)
        {
            throw std::runtime_error("Compatibility Gate Failed: Different IAP Fingerprint, Layout, Identity Or "
                                     "Firmware. No Firmware Written.");
        }

        Set_Guide(L"STEP 4 OF 7 - READY FOR CONFIRMATION. Firmware Hashes, Bootloader Fingerprint And Ordered Payload "
                  L"Passed. Close Every IAP Explorer Window.");
        if (!Confirm_Guide(L"TARGET SERIAL: " + Session.Serial +
                           L"\nModel: FNIRSI 2C53T / Compatible V1.2.0 (Your Confirmation)\nBootloader Fingerprint: "
                           L"MATCH\nPatch And Factory Recovery Hashes: MATCH\n\nThis Will Replace The Identified "
                           L"Meter's MCU Application. This Windows Physical-write Path And Another Hardware Unit Have "
                           L"Not Yet Been Qualified. An Interruption Or Incompatible Board May Leave It Unusable. "
                           L"Verify The Meter Is The Intended Device, All Leads Disconnected, Battery Charged, And "
                           L"Close Every IAP Explorer Window.\n\nPerform ONE Firmware Upload? No Is The Default."))
        {
            Workflow.Live_Capture = false;
            Workflow.Plan_Ready = false;
            Finish_Guided(L"COMMISSION CANCELLED - Operator declined physical write. Nothing written. ZIP ready.");
            return;
        }

        // Only This Second Explicit User Confirmation Permits The Physical Writer
        Record_Compatibility_Confirmation();
        Set_Guide(L"STEP 5 OF 7 - PROGRAMMING. Do NOT Unplug USB, Press Meter Buttons Or Interrupt Power. Progress "
                  L"Shows Acknowledged Sectors.");
        const auto Outcome = Flash_Approved_Image(Recovery, false);
        if (Outcome == Transfer_Outcome::Volume_Busy_No_Write)
        {
            Finish_Guided(
                L"COMMISSION STOPPED - Windows could not lock IAP. No firmware write commands attempted. Save ZIP.");
            return;
        }

        if (Outcome == Transfer_Outcome::Stopped)
        {
            Finish_Guided(
                L"COMMISSION STOPPED - Preflight or transfer failed. Do not retry or force-power-off. Send this ZIP.");
            return;
        }

        // A Completed USB Write Sequence Is Not Proof Of A Successful MCU Update
        if (!Wait_For_Mode(Guide::USB_Mode::Not_Enumerated, 40,
                           L"STEP 6 OF 7 - WAIT FOR REBOOT. Do not remove USB or force-power-off. Transfer completion "
                           L"alone does not prove installation.",
                           true))
        {
            Finish_Guided(L"COMMISSION WAIT STOPPED - Programming completion not established. Leave meter alone and "
                          L"send this ZIP. Do not retry.");
            return;
        }

        if (!Wait_For_Mode(
                Guide::USB_Mode::HID_Ready, 90,
                L"STEP 6 OF 7 - ON METER: ONLY after programming finishes and the meter powers off/reboots, power ON "
                L"normally if off. Scope/meter mode, USB Sharing OFF, USB connected. Waiting for this same serial."))
        {
            Finish_Guided(
                L"COMMISSION NOT VERIFIED - No validated HID for this instrument. Send this ZIP; do not reflash.");
            return;
        }

        // Verify The Same Instrument After It Returns To The Supported HID Mode
        Set_Guide(L"STEP 7 OF 7 - BACKUP & VERIFY. Reading Two Calibration Copies And Actual Firmware. Keep This Meter "
                  L"Connected In The SAME Mode.");
        const bool Verified = Backup_And_Verify(Firmware, false);
        Finish_Guided(Verified ? L"COMMISSION SUCCESS - Firmware verified. Calibration saved under this serial. ZIP "
                                 L"ready. Independently validate measurement accuracy before industrial use."
                               : L"COMMISSION NOT VERIFIED - HID readback did not pass. Send ZIP; no retry.");
    }
    catch (const std::exception& Exception)
    {
        Workflow.Plan_Ready = false;
        Workflow.Live_Capture = false;
        Workflow.Compatibility_Confirmed = false;
        Write_Log(L"Commission Exception: " + Wide_Text(Exception.what()));
        Finish_Guided(L"COMMISSION STOPPED: " + Wide_Text(Exception.what()) +
                      L". Do not retry automatically. Send this ZIP.");
    }
}

// Read A Recent Same-Serial Preflight From A Completed No-Write Session
// Reject Any Subsequent Physical Authorization, Invalid Readback Or Consumed Checkpoint
fs::path Find_Scope_Preflight()
{
    const auto Serial_Folder = Program_Paths.Diagnostics_Root / Session.Serial;
    if (Session.Serial != Guide::Full_Scope_Serial || !fs::is_directory(Serial_Folder))
    {
        return {};
    }

    fs::path Newest;
    for (const auto& Entry : fs::directory_iterator(Serial_Folder))
    {
        const auto Folder = Entry.path();

        if (Folder == Session.Folder || !Entry.is_directory() || Entry.is_symlink())
        {
            continue;
        }

        if (!Elite::Session_Names::Is_Session_Name(Folder.filename().wstring(), L"Full Scope Upgrade"))
        {
            continue;
        }

        const auto Report = Folder / L"HID_Verification_Pre_Scope.txt";
        if (fs::is_regular_file(Report) && !fs::is_symlink(Report) &&
            (Newest.empty() || fs::last_write_time(Report) > fs::last_write_time(Newest)))
        {
            Newest = Report;
        }
    }

    if (Newest.empty())
    {
        return {};
    }

    const auto Source = Newest.parent_path();
    const auto Finished = Source / L"Guided_Result.txt";
    const auto Prepared_At = fs::last_write_time(Newest);
    const auto Age = fs::file_time_type::clock::now() - Prepared_At;

    // A Preflight Can Be Resumed For Two Hours At Most, Never After A Write Attempt
    if (Age < std::chrono::seconds(0) || Age > std::chrono::hours(2) ||
        fs::exists(Source / L"Scope_Preflight_Consumed.txt") ||
        fs::exists(Source / L"Compatibility_Confirmation.txt") || fs::exists(Source / L"Physical_Upload_Result.txt") ||
        !fs::is_regular_file(Finished) || fs::is_symlink(Finished))
    {
        return {};
    }

    const auto Finished_Bytes = IAP::Read_Binary(Finished, 16384);
    if (!Guide::Scope_Resume_Result(std::string(Finished_Bytes.begin(), Finished_Bytes.end())))
    {
        return {};
    }

    // A Later Local Authorization Or Verification Prevents Reuse Of Earlier Readback
    for (const auto& Entry : fs::directory_iterator(Serial_Folder))
    {
        if (!Entry.is_directory() || Entry.is_symlink() || Entry.path() == Source)
        {
            continue;
        }

        for (const auto Name :
             {L"Compatibility_Confirmation.txt", L"Physical_Upload_Result.txt", L"HID_Verification_Post_Scope.txt",
              L"HID_Verification_Result.txt", L"Scope_Preflight_Consumed.txt"})
        {
            const auto Evidence = Entry.path() / Name;
            if (fs::exists(Evidence) && fs::last_write_time(Evidence) >= Prepared_At)
            {
                return {};
            }
        }
    }

    Guide::Scope_Preflight Evidence;
    const auto Bytes = IAP::Read_Binary(Newest, 16384);
    if (!Guide::Parse_Scope_Preflight(Bytes, Evidence))
    {
        return {};
    }

    // Revalidate The Actual Private Calibration File And Its Original Table
    const auto Backup = Serial_Folder / L"Calibration" / Wide_Text(Evidence.Backup_Name);
    if (!fs::is_regular_file(Backup) || fs::is_symlink(Backup))
    {
        return {};
    }

    const auto Calibration = IAP::Read_Binary(Backup, 4096);
    if (Calibration.size() != 4096 || SHA256_Text(Calibration) != Wide_Text(Evidence.Backup_SHA))
    {
        return {};
    }

    const IAP::Byte_Array Table(Calibration.begin() + 0x38, Calibration.begin() + 0x130);
    const auto Populated =
        std::count_if(Table.begin(), Table.end(), [](auto Byte_Value) { return Byte_Value != 0xff; });
    if (!Guide::Scope_Baseline_Matches(Session.Serial, SHA256_Text(Table), static_cast<std::size_t>(Populated)))
    {
        return {};
    }

    return Newest;
}

// Mark The Original Evidence Used Before Authorizing The Physical Writer
// Create New Refuses A Second Use Even Across Multiple Manager Processes
void Consume_Scope_Preflight(const fs::path& Report)
{
    if (Report.empty() || !fs::is_regular_file(Report))
    {
        throw std::runtime_error("Preflight Report Is Missing.");
    }

    const auto Age = fs::file_time_type::clock::now() - fs::last_write_time(Report);
    if (Age < std::chrono::seconds(0) || Age > std::chrono::hours(2))
    {
        throw std::runtime_error("Preflight Is Older Than Two Hours. Repeat The Read-Only Check First.");
    }

    const auto Marker = Report.parent_path() / L"Scope_Preflight_Consumed.txt";
    Validate_Output_Folder(Marker.parent_path());

    const HANDLE File =
        CreateFileW(Marker.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);

    if (File == INVALID_HANDLE_VALUE)
    {
        throw std::runtime_error("Preflight Already Used Or Cannot Be Marked. No Write Permitted.");
    }

    CloseHandle(File);
    Write_Text(Marker, "Preflight consumed before physical authorization. New session: " +
                           Session.Folder.filename().u8string() + "\n");

    if (Marker.parent_path() == Session.Folder)
    {
        Add_Report(Marker);
    }

    Write_Log(L"Scope Preflight Consumed: " + Marker.wstring());
}

// Enable Full Scope Acquisition Only After Same-Unit Minimal Firmware And Calibration Verification
// A Separate Explicit Confirmation Is Required Before The One Authorized Transfer
void Guided_Full_Scope_Update()
{
    if (!Guide::Has_Qualified_Meter)
    {
        return;
    }

    New_Session(L"Full Scope Upgrade");
    Loaded_Data.Snapshot.clear();

    // A Session Cannot Leave A Physical Plan Armed After A Decline, Timeout Or Error
    struct Reset_Plan
    {
        ~Reset_Plan()
        {
            Workflow.Plan_Ready = false;
            Workflow.Live_Capture = false;
            Workflow.Compatibility_Confirmed = false;
        }
    } Reset_Plan;

    try
    {
        Set_Guide(
            L"STEP 1 OF 7 - IDENTIFY. Close Other Meter Programs, Disconnect All Leads And Connect Only The Charged Development "
            L"Meter. Detecting Normal HID Or Firmware Upgrade Mode.");

        if (!Wait_For_Mode(Guide::USB_Mode::HID_Ready, 90,
                           L"STEP 1 OF 7 - Connect one meter in normal Oscilloscope mode (USB Sharing OFF), or already "
                           L"in Firmware Upgrade mode.",
                           false, true))
        {
            Finish_Guided(L"SCOPE UPGRADE STOPPED - Neither validated HID nor IAP detected. Nothing written.");
            return;
        }

        const auto Initial = Probe_Meter();
        Save_USB_Observation(Initial);
        Enforce_Bound_Identity(Initial);

        if (Initial.Serial != Session.Serial ||
            (Initial.Mode != Guide::USB_Mode::HID_Ready && Initial.Mode != Guide::USB_Mode::IAP))
        {
            throw std::runtime_error("Meter Mode Or Identity Changed Unexpectedly.");
        }

        const bool Resume_IAP = Initial.Mode == Guide::USB_Mode::IAP;

        if (Session.Serial != Guide::Full_Scope_Serial)
        {
            throw std::runtime_error(
                "Full-Scope Candidate Is Restricted To The Previously Verified Original Development Meter.");
        }

        Set_Guide(L"STEP 2 OF 7 - LOCAL FIRMWARE. Verifying The Exact Full-scope Candidate, Minimal Rollback And "
                  L"Original Factory Recovery BINs.");

        auto Minimal = Known_Calibration_Firmware();
        if (Minimal.empty())
        {
            Minimal = Request_Firmware_File(false);
        }

        const auto Rollback = Cache_Verified_Firmware(Minimal, false);

        auto Original = Stock_Recovery_Path();
        if (Original.empty())
        {
            Original = Request_Firmware_File(true);
        }

        const auto Recovery = Cache_Verified_Firmware(Original, true);

        auto Candidate = Known_Scope_Firmware();
        if (Candidate.empty())
        {
            Candidate = Request_Firmware_File(false, true);
        }

        const auto Firmware = Cache_Verified_Firmware(Candidate, false, true);

        bool Preflight_Passed = false;
        fs::path Preflight_Report;

        if (Resume_IAP)
        {
            Set_Guide(L"STEP 3 OF 7 - RESUME. Firmware Upgrade Detected. Looking For A Recent Completed Read-only "
                      L"Preflight For This Serial.");

            Preflight_Report = Find_Scope_Preflight();
            if (Preflight_Report.empty())
            {
                throw std::runtime_error("No Eligible Unused Preflight In This Program Folder Within The Last Two "
                                         "Hours. Return To Normal Oscilloscope Mode And Prepare Once.");
            }

            if (!Confirm_Scope_Ready(
                    L"FIRMWARE UPGRADE MODE DETECTED\n\nA Recent Read-only Preflight And Its Private Calibration "
                    L"Backup Passed. The Meter Does Not Expose MCU Firmware Readback In IAP Mode.\n\nConfirm This Is "
                    L"The SAME Meter, There Has Been NO Firmware Update, Calibration Change, Or Uncertain Programming "
                    L"Attempt Since That Preflight, And The Meter Is Idle At Firmware Upgrade.\n\nYes = Resume "
                    L"Preparation (No Firmware Write Yet)\nNo = Stop Without Writing"))
            {
                Finish_Guided(L"SCOPE UPGRADE CANCELLED - Resume not confirmed. Nothing written.");
                return;
            }

            const auto Saved = IAP::Read_Binary(Preflight_Report, 16384);
            const auto Report = Session.Folder / L"Resumed_Pre_Scope_Verification.txt";
            IAP::Write_Binary(Report, Saved);
            Add_Report(Report);
            Write_Text(Session.Folder / L"Scope_Resume_Confirmation.txt",
                       "Local preflight source: " + Preflight_Report.parent_path().filename().u8string() +
                           "\nOperator confirmed same idle meter and no intervening firmware or calibration changes or "
                           "uncertain write.\n");
            Add_Report(Session.Folder / L"Scope_Resume_Confirmation.txt");
            Write_Log(L"Resuming Previously Verified Same-Unit Preflight: " + Preflight_Report.wstring());
            Preflight_Passed = true;
        }
        else
        {
            Set_Guide(L"STEP 3 OF 7 - READ ONLY. Reading Calibration Twice And Actual MCU Firmware. Progress Is "
                      L"READBACK, Not A Firmware Upload. Do Not Change Mode Yet.");

            Preflight_Passed =
                Backup_And_Verify(Rollback, false, Known_Minimal_SHA, true, L"HID_Verification_Pre_Scope.txt");
            if (!Preflight_Passed)
            {
                throw std::runtime_error("Original Minimal Image Or Calibration Baseline Did Not Verify. No Write "
                                         "Permitted. If Already Upgraded, Use CHECK / BACK UP.");
            }

            Preflight_Report = Session.Folder / L"HID_Verification_Pre_Scope.txt";

            Set_Guide(L"STEP 4 OF 7 - READBACK COMPLETE. Nothing Written. Restart Meter Manually In Firmware Upgrade "
                      L"Mode, Then Select Yes In The Dialog.");

            // No Timer Runs While The Operator Unplugs And Restarts The Meter
            if (!Confirm_Scope_Ready(
                    L"READBACK COMPLETE - NOTHING HAS BEEN WRITTEN\n\nCalibration And Current Minimal Firmware Both "
                    L"Match. The Meter Is Still Running Normally And Will NOT Shut Off Automatically.\n\n1. Unplug "
                    L"USB.\n2. Turn The Meter OFF Using Its Normal Power-off Procedure.\n3. Restart It In Firmware "
                    L"Upgrade Mode Using The MENU + POWER Procedure You Have Used Before.\n4. Reconnect USB Only After "
                    L"Firmware Upgrade Appears.\n\nTake Your Time. No Countdown Is Running.\n\nYes = The Meter Is In "
                    L"Firmware Upgrade; Continue\nNo = Save This Preflight And Resume Later"))
            {
                Finish_Guided(L"SCOPE PREFLIGHT COMPLETE - Nothing written. Resume with ENABLE LIVE SCOPE in Firmware "
                              L"Upgrade mode.");
                return;
            }
        }

        if (!Wait_For_Mode(Guide::USB_Mode::IAP, 180,
                           L"STEP 4 OF 7 - Detecting the SAME meter in Firmware Upgrade mode. Close IAP Explorer "
                           L"windows. No firmware has been written."))
        {
            Finish_Guided(L"SCOPE UPGRADE STOPPED - IAP not detected or wait cancelled. Nothing written.");
            return;
        }

        Set_Guide(L"STEP 5 OF 7 - PREFLIGHT. Capturing The Live Bootloader And Simulating The Exact Ordered Full-scope "
                  L"Transfer. No Write Yet.");
        Capture_And_Analyze(false, false);
        Inspect_Firmware(Firmware);

        if (!Guide::Scope_Upgrade_Allowed(Session.Serial, Loaded_Data.Firmware_Hash, Preflight_Passed))
        {
            throw std::runtime_error("Full Scope Authorization Failed.");
        }

        Plan_Transfer(false, Preflight_Passed);
        if (!Workflow.Plan_Ready)
        {
            throw std::runtime_error("IAP Fingerprint Or Physical Plan Did Not Pass. Nothing Written.");
        }

        Set_Guide(L"STEP 5 OF 7 - READY FOR CONFIRMATION. Close All IAP Explorer Windows.");

        if (!Confirm_Guide(
                L"TARGET SERIAL: " + Session.Serial +
                L"\nModel: FNIRSI 2C53T / Compatible V1.2.0\n\nVerified Minimal Firmware And Original Calibration "
                L"Evidence: MATCH\nFull-scope Candidate, Factory Recovery, Minimal Rollback And IAP Fingerprint: "
                L"MATCH\n\nThis Scope Firmware Was Installed And Verified On The Original Meter. Writing It Can Still "
                L"Cause "
                L"Instability Or Incorrect Measurements. Confirm Leads Disconnected, Battery Charged, And All IAP "
                L"Explorer Windows Closed.\n\nPerform ONE Firmware Upload? No Is The Default."))
        {
            Finish_Guided(L"SCOPE UPGRADE CANCELLED - Operator declined. Nothing written.");
            return;
        }

        if (Resume_IAP && Find_Scope_Preflight() != Preflight_Report)
        {
            throw std::runtime_error("Prior Scope Preflight Is No Longer Eligible. No Write Permitted.");
        }

        Consume_Scope_Preflight(Preflight_Report);
        Record_Compatibility_Confirmation();
        Set_Guide(L"STEP 6 OF 7 - WAITING FOR WINDOWS VOLUME LOCK. NO FIRMWARE WRITE COMMANDS YET. Keep The Meter "
                  L"Connected In Firmware Upgrade Mode.");

        const auto Retry_Lock = [&](unsigned Error, const std::wstring& Mount_Paths)
        {
            Set_Guide(L"STEP 6 OF 7 - WINDOWS IAP VOLUME BUSY. No Firmware Write Commands Attempted. Close Windows Or "
                      L"Programs Accessing The IAP Drive.");

            return Confirm_Scope_Ready(
                L"WINDOWS DID NOT GRANT EXCLUSIVE IAP ACCESS\n\nMount Path: " + Mount_Paths + L"\nWindows Error: " +
                std::to_wstring(Error) +
                L"\n\nNo Firmware Write Commands Have Been Attempted. Close File Explorer Windows, Terminals With IAP "
                L"As Their Working Directory, And Other Programs Accessing This Drive. Do Not Eject, Unplug, Format Or "
                L"Force-dismount The Meter.\n\nYes = Retry The Exclusive Lock And Continue The Already Confirmed "
                L"Update If It Succeeds\nNo = Stop With No Firmware Write");
        };

        const auto Begin_Write = [&]()
        {
            // Recheck Freshness After Any Operator Pause While Waiting For The Windows Lock
            const auto Age = fs::file_time_type::clock::now() - fs::last_write_time(Preflight_Report);
            if (Age < std::chrono::seconds(0) || Age > std::chrono::hours(2))
            {
                throw std::runtime_error("Preflight Expired Before First Firmware Command. No Firmware Commands Sent.");
            }

            Set_Guide(L"STEP 6 OF 7 - PROGRAMMING. Exclusive Lock And Locked-volume Readback Passed. Do NOT Disconnect "
                      L"USB, Press Buttons Or Interrupt Power.");
        };

        const auto Outcome = Flash_Approved_Image(Recovery, false, Preflight_Passed, Retry_Lock, Begin_Write);

        if (Outcome == Transfer_Outcome::Volume_Busy_No_Write)
        {
            Finish_Guided(L"SCOPE UPGRADE STOPPED - Exclusive Windows volume lock unavailable. No firmware write "
                          L"commands attempted. Send ZIP.");
            return;
        }

        if (Outcome == Transfer_Outcome::Stopped)
        {
            Finish_Guided(
                L"SCOPE UPGRADE STOPPED - Write result not verified. Do not retry or force-power-off. Send ZIP.");
            return;
        }

        if (!Wait_For_Mode(
                Guide::USB_Mode::Not_Enumerated, 40,
                L"STEP 6 OF 7 - Waiting for programming to finish and meter to shut down or reboot. Do not interrupt.",
                true))
        {
            Finish_Guided(L"SCOPE UPGRADE NOT VERIFIED - Programming completion not established. Do not retry or "
                          L"force-power-off. Send ZIP.");
            return;
        }

        Set_Guide(L"STEP 7 OF 7 - TRANSFER ENDED. Firmware Installation Is Not Verified Yet. Wait For The Meter To "
                  L"Finish, Then Return To Normal Oscilloscope Mode.");

        if (!Confirm_Scope_Ready(
                L"PROGRAMMING TRANSFER ENDED - READBACK STILL REQUIRED\n\nIf The Meter Has Completed The Update And "
                L"Shut Down, Power It On Normally. If Already Running Normally, Leave It On. Do Not Force A Restart "
                L"While Programming Is Active Or Uncertain.\n\nSelect Oscilloscope Mode, USB Sharing OFF. Connect "
                L"USB.\n\nYes = Update Visibly Completed And Meter Is In Normal Mode; Verify Now\nNo = Stop And Save "
                L"Diagnostics Without Claiming Verification"))
        {
            Finish_Guided(L"SCOPE UPGRADE NOT VERIFIED - Operator stopped before final HID readback. Save ZIP; do not "
                          L"retry automatically.");
            return;
        }

        if (!Wait_For_Mode(Guide::USB_Mode::HID_Ready, 180,
                           L"STEP 7 OF 7 - Detecting the same meter in normal measurement mode, USB Sharing OFF."))
        {
            Finish_Guided(
                L"SCOPE UPGRADE NOT VERIFIED - Normal HID did not return. Send ZIP; do not reflash automatically.");
            return;
        }

        Set_Guide(L"STEP 7 OF 7 - VERIFY. Reading And Comparing Actual Full-scope Firmware And Calibration With The "
                  L"Pre-upgrade Baseline.");
        const bool Verified =
            Backup_And_Verify(Firmware, false, Known_Scope_SHA, true, L"HID_Verification_Post_Scope.txt");

        Finish_Guided(
            Verified
                ? L"FULL SCOPE VERIFIED - Firmware and calibration baseline match. Close Manager, open your viewer program, and "
                  L"test waveforms with a known safe low-voltage signal. ZIP ready."
                : L"SCOPE UPGRADE NOT VERIFIED - Firmware or calibration check failed. Send ZIP; no automatic retry.");
    }
    catch (const std::exception& Exception)
    {
        Write_Log(L"Full Scope Upgrade Stopped: " + Wide_Text(Exception.what()));
        Finish_Guided(L"SCOPE UPGRADE STOPPED: " + Wide_Text(Exception.what()) +
                      L". Send ZIP; do not retry automatically.");
    }
}

// Window State And UI Command Dispatch
// Refresh Button Availability, Status And Identity From The Current Workflow State
void Refresh_Window()
{
    Set_View_Text(Main_Controls.Identity_View,
                  L"Instrument: " + (Session.Serial.empty() ? std::wstring(L"Not Identified") : Session.Serial));
    const std::wstring Paths =
        L"Program: " + Program_Paths.Program_Folder.wstring() +
        (Session.Last_ZIP.empty() ? L"" : L"    |    Last ZIP: " + Session.Last_ZIP.filename().wstring());
    Set_View_Text(Main_Controls.Path_View, Paths);
    std::wstring Status = L"Ready";
    if (Workflow.Advanced_Visible)
    {
        Status += Loaded_Data.Target.Interface_Path.empty() ? L"   |   IAP Not Validated" : L"   |   IAP Validated";
        Status += L"   |   Snapshot: " + std::wstring(Loaded_Data.Snapshot.empty() ? L"None" : L"Complete");
        Status += L"   |   Firmware: " +
                  std::wstring(Loaded_Data.Firmware.empty() ? L"None" : Loaded_Data.Firmware_Path.filename().wstring());
    }
    else if (!Session.Last_ZIP.empty())
    {
        Status += L"   |   Last Diagnostic ZIP Available";
    }

    Set_Status(Status, Elite::Manager::Message_Kind::Good);
    for (HWND Button : Main_Controls.Buttons)
    {
        EnableWindow(Button, !Workflow.Busy);
    }

    EnableWindow(Main_Controls.Buttons[16], Workflow.Busy && Workflow.Waiting_For_Meter);
    EnableWindow(Main_Controls.Buttons[19], TRUE);
    // Documentation Is Safe To Open During A Wait
    if (!Workflow.Busy)
    {
        EnableWindow(Main_Controls.Buttons[4], !Loaded_Data.Snapshot.empty() && !Loaded_Data.Firmware.empty());
        EnableWindow(Main_Controls.Buttons[6], TRUE);
        EnableWindow(Main_Controls.Buttons[8], !Loaded_Data.Snapshot.empty());
        EnableWindow(Main_Controls.Buttons[10], !Session.Folder.empty());
        EnableWindow(Main_Controls.Buttons[12],
                     Workflow.Plan_Ready && Workflow.Live_Capture && Loaded_Data.Firmware_Hash != Known_Scope_SHA);
        EnableWindow(Main_Controls.Buttons[18],
                     Guide::Is_Valid_Serial(Session.Serial) &&
                         fs::is_directory(Program_Paths.Diagnostics_Root / Session.Serial / L"Calibration"));
    }
}

// Start A Single Background Operation; Marshal Completion/Errors To The Main Window
void Start_Operation(std::function<void()> Operation, bool Guided = false)
{
    // Allow Only One Active Worker; The Window Owns Operation-Start State
    if (Workflow.Busy)
    {
        return;
    }

    Workflow.Busy = true;
    Session.Previous_ZIP = Session.Last_ZIP;
    Refresh_Window();
    SendMessageW(Main_Controls.Progress_View, PBM_SETPOS, 0, 0);
    Set_Status(L"Working... Wait For The Operation To Finish.", Elite::Manager::Message_Kind::Busy);
    try
    {
        std::thread(
            [Operation = std::move(Operation), Guided]()
            {
                bool Success = true;
                try
                {
                    Operation();
                }
                catch (const std::exception& Exception)
                {
                    Success = false;
                    Write_Log(L"STOP: " + Wide_Text(Exception.what()));
                    if (Guided)
                    {
                        Set_Guide(L"STOPPED: " + Wide_Text(Exception.what()) +
                                  L". If No New ZIP Was Saved, Inspect The Program Log Folder.");
                    }
                }
                catch (...)
                {
                    Success = false;
                    Write_Log(L"STOP: Unexpected Exception.");
                }

                PostMessageW(Main_Controls.Window, Message_Done, Success, Guided ? 1 : 0);
            })
            .detach();
    }
    catch (...)
    {
        Workflow.Busy = false;
        Refresh_Window();
        Append_Log_View(L"STOP: The Operation Could Not Start");
    }
}

// Show An Existing-File Selection Dialog Rooted In The Relevant Program Directory
fs::path Pick_File(const wchar_t* Filter, const fs::path& Initial = {})
{
    wchar_t Path[32768]{};
    OPENFILENAMEW Dialog{};
    Dialog.lStructSize = sizeof(Dialog);
    Dialog.hwndOwner = Main_Controls.Window;
    Dialog.lpstrFilter = Filter;
    Dialog.lpstrFile = Path;
    Dialog.nMaxFile = 32768;
    const std::wstring Initial_Directory = Initial.wstring();
    Dialog.lpstrInitialDir = Initial_Directory.empty() ? nullptr : Initial_Directory.c_str();
    Dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    return GetOpenFileNameW(&Dialog) ? fs::path(Path) : fs::path();
}

// Open A Directory Or Select A Diagnostic File In Windows Explorer
void Reveal_Path(const fs::path& Path, bool Select)
{
    if (Path.empty() || !fs::exists(Path))
    {
        MessageBoxW(Main_Controls.Window, L"File Or Folder Not Available.", App_Title, MB_ICONWARNING);
        return;
    }

    if (Select)
    {
        const std::wstring Argument = L"/select,\"" + Path.wstring() + L"\"";
        const auto Result = reinterpret_cast<INT_PTR>(
            ShellExecuteW(Main_Controls.Window, L"open", L"explorer.exe", Argument.c_str(), nullptr, SW_SHOWNORMAL));
        if (Result > 32)
        {
            return;
        }

        // Fall Back To Opening The Parent Folder If Explorer Cannot Select The File
        const auto Parent = Path.parent_path();
        const auto Fallback = reinterpret_cast<INT_PTR>(
            ShellExecuteW(Main_Controls.Window, L"open", Parent.c_str(), nullptr, nullptr, SW_SHOWNORMAL));
        if (Fallback <= 32)
        {
            MessageBoxW(Main_Controls.Window, Path.c_str(), L"Unable To Open ZIP Folder - File Saved At",
                        MB_ICONINFORMATION);
        }
    }
    else if (reinterpret_cast<INT_PTR>(
                 ShellExecuteW(Main_Controls.Window, L"open", Path.c_str(), nullptr, nullptr, SW_SHOWNORMAL)) <= 32)
    {
        MessageBoxW(Main_Controls.Window, Path.c_str(), L"Unable To Open Folder", MB_ICONINFORMATION);
    }
}

// Open The Local PDF With The Default Windows Viewer And Explain Missing-File Errors
void Open_Help_Manual()
{
    const auto Path = Program_Paths.Supplied_Folder / L"Documents" / Help_Manual_Name;
    std::error_code Error;
    if (!fs::is_regular_file(Path, Error))
    {
        const auto Message = L"Help File Not Found. Put The Supplied Help File Here:\n\n" + Path.wstring();
        MessageBoxW(Main_Controls.Window, Message.c_str(), L"Help - File Missing", MB_OK | MB_ICONWARNING);
        return;
    }

    const auto Result = reinterpret_cast<INT_PTR>(ShellExecuteW(Main_Controls.Window, L"open", Path.c_str(), nullptr,
                                                                Program_Paths.Program_Folder.c_str(), SW_SHOWNORMAL));
    if (Result <= 32)
    {
        const auto Message = L"Windows Could Not Open The Help File (Shell Error " + std::to_wstring(Result) +
                             L"). Open It With A Web Browser:\n\n" + Path.wstring();
        MessageBoxW(Main_Controls.Window, Message.c_str(), L"Help", MB_OK | MB_ICONWARNING);
    }
}

// Display One Validated Sector Of The Local In-Memory IAP Snapshot
void Show_Sector()
{
    wchar_t Value[32]{};
    GetWindowTextW(Main_Controls.LBA_Edit, Value, 32);
    wchar_t* End = nullptr;
    const auto LBA = wcstoul(Value, &End, 10);
    if (End == Value || *End || LBA >= IAP::Sector_Count)
    {
        MessageBoxW(Main_Controls.Window, L"Enter LBA 0 Through 4094.", App_Title, MB_ICONWARNING);
        return;
    }

    const auto Formatted = Wide_Text(IAP::Format_HEX(Loaded_Data.Snapshot, LBA));
    std::wstring Text;
    for (wchar_t Character : Formatted)
    {
        if (Character == L'\n')
        {
            Text += L'\r';
        }

        Text += Character;
    }

    SetWindowTextW(Main_Controls.Hex_View, Text.c_str());
}

// Place Operator Controls And Resize The Log And Advanced Hex Panes
void Layout_Window(int Width, int Height)
{
    const int Padding = 12;
    const int Gap = 6;
    const int Button_Width = 180;
    const int Button_Height = 30;
    MoveWindow(Main_Controls.Buttons[14], Padding, 12, 230, 44, TRUE);
    MoveWindow(Main_Controls.Buttons[15], Padding + 236, 12, 256, 44, TRUE);
    // Enable Live Scope Is Shown Only In The Private Build For The Qualified Meter
    MoveWindow(Main_Controls.Buttons[20], Padding + 498, 12, 230, 44, TRUE);
    ShowWindow(Main_Controls.Buttons[20], Guide::Has_Qualified_Meter ? SW_SHOW : SW_HIDE);
    MoveWindow(Main_Controls.Buttons[16], Padding + (Guide::Has_Qualified_Meter ? 734 : 498), 12, 110, 44, TRUE);
    MoveWindow(Main_Controls.Identity_View, Padding + 856, 16, std::max(50, Width - 2 * Padding - 856), 44, TRUE);
    MoveWindow(Main_Controls.Guide_View, Padding, 64, Width - 2 * Padding, 112, TRUE);
    MoveWindow(Main_Controls.Buttons[6], Padding, 184, 180, 32, TRUE);
    MoveWindow(Main_Controls.Buttons[7], Padding + 186, 184, 180, 32, TRUE);
    MoveWindow(Main_Controls.Buttons[18], Padding + 372, 184, 180, 32, TRUE);
    MoveWindow(Main_Controls.Buttons[17], Padding + 558, 184, 180, 32, TRUE);
    MoveWindow(Main_Controls.Buttons[19], Padding + 744, 184, 180, 32, TRUE);
    int Advanced_Index = 0;
    for (int Index = 0; Index < 14; Index++)
    {
        if (Index == 6 || Index == 7)
        {
            continue;
        }

        ShowWindow(Main_Controls.Buttons[Index], Workflow.Advanced_Visible ? SW_SHOW : SW_HIDE);
        if (Workflow.Advanced_Visible)
        {
            MoveWindow(Main_Controls.Buttons[Index], Padding + (Advanced_Index % 6) * (Button_Width + Gap),
                       224 + (Advanced_Index / 6) * (Button_Height + Gap), Button_Width, Button_Height, TRUE);
            ++Advanced_Index;
        }
    }

    const int Status_Top = Workflow.Advanced_Visible ? 302 : 224;
    ShowWindow(Main_Controls.LBA_Edit, Workflow.Advanced_Visible ? SW_SHOW : SW_HIDE);
    if (Workflow.Advanced_Visible)
    {
        MoveWindow(Main_Controls.LBA_Edit, Width - 122, Status_Top, 110, 26, TRUE);
    }

    MoveWindow(Main_Controls.Status_View, Padding, Status_Top,
               Width - 3 * Padding - Clock_Width - (Workflow.Advanced_Visible ? 120 : 0), 26, TRUE);
    MoveWindow(Main_Controls.Clock_View, Width - Padding - Clock_Width - (Workflow.Advanced_Visible ? 120 : 0),
               Status_Top, Clock_Width, 26, TRUE);
    MoveWindow(Main_Controls.Progress_View, Padding, Status_Top + 28, Width - 2 * Padding, 17, TRUE);
    MoveWindow(Main_Controls.Path_View, Padding, Status_Top + 51, Width - 2 * Padding, 25, TRUE);
    const int Pane_Top = Status_Top + 81;
    const int Pane_Height = std::max(50, Height - Pane_Top - Padding);
    if (Workflow.Advanced_Visible)
    {
        const int Pane_Width = (Width - 3 * Padding) / 2;
        MoveWindow(Main_Controls.Log_View, Padding, Pane_Top, Pane_Width, Pane_Height, TRUE);
        MoveWindow(Main_Controls.Hex_View, 2 * Padding + Pane_Width, Pane_Top, Width - 3 * Padding - Pane_Width,
                   Pane_Height, TRUE);
        ShowWindow(Main_Controls.Hex_View, SW_SHOW);
    }
    else
    {
        ShowWindow(Main_Controls.Hex_View, SW_HIDE);
        MoveWindow(Main_Controls.Log_View, Padding, Pane_Top, Width - 2 * Padding, Pane_Height, TRUE);
    }
}

// Handle Control Creation, Messages, Device Notifications And Operator Commands
LRESULT CALLBACK Window_Procedure(HWND Window, UINT Message, WPARAM Word_Parameter, LPARAM Long_Parameter)
{
    switch (Message)
    {
        // Create Controls And Register The Device-Interface Notification
        case WM_CREATE:
        {
            Main_Controls.Window = Window;
            DEV_BROADCAST_DEVICEINTERFACE_W Filter{};
            Filter.dbcc_size = sizeof(Filter);
            Filter.dbcc_devicetype = DBT_DEVTYP_DEVICEINTERFACE;
            Filter.dbcc_classguid = Disk_Interface_GUID;
            Main_Controls.Device_Notification =
                RegisterDeviceNotificationW(Window, &Filter, DEVICE_NOTIFY_WINDOW_HANDLE);
            const wchar_t* Labels[] = {L"Detect Instrument",
                                       L"Capture + Analyze + ZIP",
                                       L"Open Snapshot",
                                       L"Inspect Firmware",
                                       L"Simulate Transfer",
                                       L"Save Diagnostics ZIP",
                                       L"Open ZIP Folder",
                                       L"Open Program Folder",
                                       L"View LBA",
                                       L"Copy Log",
                                       L"Open Session Folder",
                                       L"Prepare Calibration",
                                       L"Upload Verified",
                                       L"Backup + Verify HID",
                                       L"CHECK / BACK UP",
                                       L"COMMISSION NEW 2C53T",
                                       L"Cancel Wait",
                                       L"Show Advanced Tools",
                                       L"Open Calibration Folder",
                                       L"Help / Recovery Manual",
                                       L"ENABLE LIVE SCOPE"};

            for (int Index = 0; Index < Button_Count; Index++)
            {
                Main_Controls.Buttons[Index] =
                    CreateWindowW(L"BUTTON", Labels[Index], WS_CHILD | WS_VISIBLE | WS_TABSTOP, 0, 0, 0, 0, Window,
                                  reinterpret_cast<HMENU>(INT_PTR(Command_Detect + Index)), nullptr, nullptr);
                SendMessageW(Main_Controls.Buttons[Index], WM_SETFONT,
                             reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)), TRUE);
            }

            Main_Controls.Guide_Font =
                CreateFontW(-19, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                            CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
            Main_Controls.Guide_View =
                CreateWindowExW(WS_EX_CLIENTEDGE, L"STATIC", Workflow.Guide_Text.c_str(),
                                WS_CHILD | WS_VISIBLE | SS_LEFT, 0, 0, 0, 0, Window, nullptr, nullptr, nullptr);
            SendMessageW(Main_Controls.Guide_View, WM_SETFONT, reinterpret_cast<WPARAM>(Main_Controls.Guide_Font),
                         TRUE);
            SendMessageW(Main_Controls.Buttons[14], WM_SETFONT, reinterpret_cast<WPARAM>(Main_Controls.Guide_Font),
                         TRUE);
            SendMessageW(Main_Controls.Buttons[15], WM_SETFONT, reinterpret_cast<WPARAM>(Main_Controls.Guide_Font),
                         TRUE);
            SendMessageW(Main_Controls.Buttons[20], WM_SETFONT, reinterpret_cast<WPARAM>(Main_Controls.Guide_Font),
                         TRUE);
            Main_Controls.Identity_View =
                CreateWindowW(L"STATIC", L"Instrument: Not Identified", WS_CHILD | WS_VISIBLE | SS_LEFT, 0, 0, 0, 0,
                              Window, nullptr, nullptr, nullptr);
            SendMessageW(Main_Controls.Identity_View, WM_SETFONT, reinterpret_cast<WPARAM>(Main_Controls.Guide_Font),
                         TRUE);
            Main_Controls.LBA_Edit =
                CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"0", WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_NUMBER, 0, 0,
                                0, 0, Window, nullptr, nullptr, nullptr);
            Main_Controls.Status_View =
                CreateWindowW(L"STATIC", L"", WS_CHILD | WS_VISIBLE, 0, 0, 0, 0, Window, nullptr, nullptr, nullptr);
            Main_Controls.Clock_View = CreateWindowW(L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_RIGHT, 0, 0, 0, 0,
                                                     Window, nullptr, nullptr, nullptr);
            Main_Controls.Status_Font =
                CreateFontW(-16, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                            CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
            for (HWND View : {Main_Controls.Status_View, Main_Controls.Clock_View})
            {
                SendMessageW(View, WM_SETFONT, reinterpret_cast<WPARAM>(Main_Controls.Status_Font), TRUE);
            }

            Update_Clock();
            SetTimer(Window, Clock_Timer, 1000, nullptr);
            Main_Controls.Path_View = CreateWindowW(L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_PATHELLIPSIS, 0, 0, 0, 0,
                                                    Window, nullptr, nullptr, nullptr);
            Main_Controls.Progress_View = CreateWindowW(PROGRESS_CLASSW, L"", WS_CHILD | WS_VISIBLE, 0, 0, 0, 0, Window,
                                                        nullptr, nullptr, nullptr);
            // The Rich Edit Control Can Color Each Line; The Plain One Is Used If Windows Does Not Have It
            LoadLibraryExW(L"Msftedit.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
            Main_Controls.Log_View =
                CreateWindowExW(WS_EX_CLIENTEDGE, MSFTEDIT_CLASS, L"",
                                WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL, 0, 0,
                                0, 0, Window, nullptr, nullptr, nullptr);
            if (!Main_Controls.Log_View)
            {
                Main_Controls.Log_View =
                    CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                                    WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL, 0,
                                    0, 0, 0, Window, nullptr, nullptr, nullptr);
            }

            Main_Controls.Hex_View = CreateWindowExW(
                WS_EX_CLIENTEDGE, L"EDIT", L"Capture Or Open A Snapshot, Then Enter An LBA And Click View LBA.",
                WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_HSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOHSCROLL, 0, 0, 0,
                0, Window, nullptr, nullptr, nullptr);
            Main_Controls.Fixed_Font =
                CreateFontW(-14, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                            CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, FIXED_PITCH, L"Consolas");
            SendMessageW(Main_Controls.Log_View, WM_SETFONT, reinterpret_cast<WPARAM>(Main_Controls.Fixed_Font), TRUE);
            SendMessageW(Main_Controls.Hex_View, WM_SETFONT, reinterpret_cast<WPARAM>(Main_Controls.Fixed_Font), TRUE);
            SendMessageW(Main_Controls.Log_View, EM_SETLIMITTEXT, 2000000, 0);
            SendMessageW(Main_Controls.Log_View, EM_EXLIMITTEXT, 0, 8000000);
            Append_Log_View(App_Title);
            Append_Log_View(
                L"CHECK / BACK UP: Read-only Verification For A Modified Meter. COMMISSION NEW 2C53T: Guided "
                L"Setup For A Compatible V1.2.0 Factory Meter. Follow The Top Instruction Panel; The Resulting "
                L"Diagnostic ZIP Opens Automatically.");
            Refresh_Window();
            return 0;
        }

        case WM_GETMINMAXINFO:
        {
            auto Limits = reinterpret_cast<MINMAXINFO*>(Long_Parameter);
            Limits->ptMinTrackSize = {1160, 720};
            return 0;
        }

        case WM_SIZE:
            Layout_Window(LOWORD(Long_Parameter), HIWORD(Long_Parameter));
            return 0;
        case Message_Guide_State:
        {
            const auto& State = *reinterpret_cast<const Guide_State_Message*>(Long_Parameter);
            Workflow.Guide_Text = State.Text;
            Workflow.Waiting_For_Meter = State.Waiting;
            Main_Controls.Guide_Kind =
                State.Waiting ? Elite::Manager::Message_Kind::Busy : Elite::Manager::Classify_Message(State.Text);
            InvalidateRect(Main_Controls.Guide_View, nullptr, TRUE);
            Set_View_Text(Main_Controls.Guide_View, Workflow.Guide_Text);
            Set_View_Text(Main_Controls.Identity_View,
                          L"Instrument: " + (State.Serial.empty() ? std::wstring(L"Not Identified") : State.Serial));
            EnableWindow(Main_Controls.Buttons[16], Workflow.Busy && Workflow.Waiting_For_Meter);
            return 0;
        }

        case Message_Scope_Ready:
            return MessageBoxW(Window, reinterpret_cast<const std::wstring*>(Long_Parameter)->c_str(),
                               L"Live Scope - Operator Action Required", MB_YESNO | MB_ICONINFORMATION | MB_DEFBUTTON2);
        case Message_Guide_Confirm:
            return MessageBoxW(Window, reinterpret_cast<const std::wstring*>(Long_Parameter)->c_str(),
                               L"Confirm Compatibility / Update", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2);
        case Message_Pick_Firmware:
        {
            auto& Selection = *reinterpret_cast<Firmware_Selection*>(Long_Parameter);
            const wchar_t* Instruction =
                Selection.Scope   ? L"Select APP_2C53T_V1.2.0_link_scope.bin From The Completed Full Scope Firmware "
                                    L"Build. The Program Validates Its Exact SHA-256 And Caches It."
                : Selection.Stock ? L"Select The Original Stock APP_2C53T_V1.2.0_251015.bin File. The Program Will "
                                    L"Verify And Keep A Copy."
                                  : L"Select The Previously Built APP_2C53T_V1.2.0_link_caldump.bin File. The Program "
                                    L"Will Verify And Keep A Copy.";
            if (MessageBoxW(Window, Instruction, L"One-Time Firmware File Setup", MB_OKCANCEL | MB_ICONINFORMATION) ==
                IDOK)
            {
                Selection.Path =
                    Pick_File(L"Firmware BIN (*.bin)\0*.bin\0All Files\0*.*\0",
                              Selection.Scope ? Program_Paths.Program_Folder / L"Development" / L"Build Records"
                                              : Program_Paths.Firmware_Root);
            }

            return 0;
        }

        case Message_Log:
            Append_Log_View(*reinterpret_cast<const std::wstring*>(Long_Parameter));
            return 0;
        case Message_Progress:
        {
            SendMessageW(Main_Controls.Progress_View, PBM_SETRANGE32, 0, Long_Parameter);
            SendMessageW(Main_Controls.Progress_View, PBM_SETPOS, Word_Parameter, 0);
            const auto Percent = Long_Parameter > 0 ? 100ull * static_cast<unsigned long long>(Word_Parameter) /
                                                          static_cast<unsigned long long>(Long_Parameter)
                                                    : 0ull;
            const auto Status = L"Current Step: " + std::to_wstring(Percent) + L"%   (" +
                                std::to_wstring(Word_Parameter) + L" / " + std::to_wstring(Long_Parameter) + L")";
            Set_Status(Status, Elite::Manager::Message_Kind::Busy);
            return 0;
        }

        case Message_Done:
            Workflow.Busy = false;
            Workflow.Waiting_For_Meter = false;
            if (Word_Parameter)
            {
                SendMessageW(Main_Controls.Progress_View, PBM_SETPOS,
                             SendMessageW(Main_Controls.Progress_View, PBM_GETRANGE, FALSE, 0), 0);
            }

            Refresh_Window();
            if (!Word_Parameter)
            {
                Set_Status(L"Stopped - Read The Red Lines In The Log Below", Elite::Manager::Message_Kind::Error);
            }

            if (Session.Last_ZIP != Session.Previous_ZIP && !Session.Last_ZIP.empty() &&
                fs::is_regular_file(Session.Last_ZIP))
            {
                Reveal_Path(Session.Last_ZIP, true);
            }

            return 0;

        case WM_TIMER:
            if (Word_Parameter == Clock_Timer)
            {
                Update_Clock();
                return 0;
            }

            break;

        // One Color For Each Meaning. The Words Always Say The Same Thing As The Color
        case WM_CTLCOLORSTATIC:
        {
            using Elite::Manager::Message_Kind;
            const HWND View = reinterpret_cast<HWND>(Long_Parameter);
            Message_Kind Kind = Message_Kind::Normal;
            if (View == Main_Controls.Status_View)
            {
                Kind = Main_Controls.Status_Kind;
            }
            else if (View == Main_Controls.Guide_View)
            {
                Kind = Main_Controls.Guide_Kind;
            }
            else if (View == Main_Controls.Identity_View)
            {
                Kind = Session.Serial.empty() ? Message_Kind::Normal : Message_Kind::Good;
            }
            else if (View != Main_Controls.Clock_View && View != Main_Controls.Path_View)
            {
                break;
            }

            const HDC Device_Context = reinterpret_cast<HDC>(Word_Parameter);
            SetTextColor(Device_Context, Elite::Manager::Message_Color(Kind));
            SetBkColor(Device_Context, GetSysColor(COLOR_BTNFACE));
            return reinterpret_cast<LRESULT>(GetSysColorBrush(COLOR_BTNFACE));
        }

        // Invalidate Stale Live Plans On Relevant Storage Changes While Idle
        case WM_DEVICECHANGE:
            if ((Word_Parameter == DBT_DEVICEARRIVAL || Word_Parameter == DBT_DEVICEREMOVECOMPLETE) && Long_Parameter)
            {
                auto Header = reinterpret_cast<const DEV_BROADCAST_HDR*>(Long_Parameter);
                if (Header->dbch_devicetype == DBT_DEVTYP_DEVICEINTERFACE)
                {
                    auto Device_State = reinterpret_cast<const DEV_BROADCAST_DEVICEINTERFACE_W*>(Long_Parameter);
                    std::wstring Name = Device_State->dbcc_name;
                    std::transform(Name.begin(), Name.end(), Name.begin(),
                                   [](wchar_t Character) { return static_cast<wchar_t>(std::towupper(Character)); });
                    if (Name.find(L"AT32") != std::wstring::npos && (Name.find(L"PROD_MSC_IAP") != std::wstring::npos ||
                                                                     Name.find(L"PROD_DISK0") != std::wstring::npos))
                    {
                        const std::wstring Event = Word_Parameter == DBT_DEVICEARRIVAL
                                                       ? L"FNIRSI Storage Interface Arrived."
                                                       : L"FNIRSI Storage Interface Removed.";
                        if (!Workflow.Busy)
                        {
                            Loaded_Data.Target = {};
                            Workflow.Live_Capture = false;
                            Workflow.Plan_Ready = false;
                            Workflow.Compatibility_Confirmed = false;
                            Write_Log(Event);
                            Refresh_Window();
                        }
                        else
                        {
                            Append_Log_View(Event);
                        }
                    }
                }
            }

            return 0;

        // Route Help And Cancellation First; Block Other Actions During An Active Worker
        case WM_COMMAND:
            if (LOWORD(Word_Parameter) == Command_Open_Help)
            {
                Open_Help_Manual();
                return 0;
            }

            if (LOWORD(Word_Parameter) == Command_Cancel_Wait && Workflow.Busy && Workflow.Waiting_For_Meter)
            {
                Workflow.Cancel_Requested = true;
                EnableWindow(Main_Controls.Buttons[16], FALSE);
                return 0;
            }

            if (Workflow.Busy)
            {
                return 0;
            }

            try
            {
                switch (LOWORD(Word_Parameter))
                {
                    case Command_Toggle_Advanced:
                    {
                        Workflow.Advanced_Visible = !Workflow.Advanced_Visible;
                        SetWindowTextW(Main_Controls.Buttons[17],
                                       Workflow.Advanced_Visible ? L"Hide Advanced Tools" : L"Show Advanced Tools");
                        RECT Client{};
                        GetClientRect(Window, &Client);
                        Layout_Window(static_cast<int>(Client.right), static_cast<int>(Client.bottom));
                        Refresh_Window();
                        break;
                    }

                    case Command_Detect:
                        Start_Operation(
                            []()
                            {
                                New_Session(L"Detection");
                                Loaded_Data.Snapshot.clear();
                                const auto Observation = Probe_Meter();
                                Save_USB_Observation(Observation);
                                if (!Observation.Serial.empty() && Observation.Mode != Guide::USB_Mode::Conflict)
                                {
                                    Bind_Session(Observation.Serial);
                                }

                                Set_Guide(L"USB Detection: " + std::wstring(Guide::Describe(Observation.Mode)) +
                                          L". No Firmware Written.");
                                Export_ZIP();
                            });
                        break;
                    case Command_Capture:
                        Start_Operation([]() { Capture_And_Analyze(); });
                        break;
                    case Command_Open_Snapshot:
                    {
                        const auto Path =
                            Pick_File(L"IAP Snapshot (*.bin)\0*.bin\0All Files\0*.*\0", Program_Paths.Diagnostics_Root);
                        if (!Path.empty())
                        {
                            Start_Operation([Path]() { Open_Saved_Snapshot(Path); });
                        }

                        break;
                    }

                    case Command_Inspect_Firmware:
                    {
                        const auto Path =
                            Pick_File(L"Application Firmware (*.bin)\0*.bin\0All Files\0*.*\0",
                                      Loaded_Data.Firmware_Path.empty() ? Program_Paths.Output_Root
                                                                        : Loaded_Data.Firmware_Path.parent_path());
                        if (!Path.empty())
                        {
                            Start_Operation([Path]() { Inspect_Firmware(Path); });
                        }

                        break;
                    }

                    case Command_Simulate:
                        Start_Operation([]() { Plan_Transfer(); });
                        break;
                    case Command_Save_ZIP:
                        Start_Operation(Export_ZIP);
                        break;
                    case Command_Open_ZIP_Folder:
                        if (Session.Last_ZIP.empty())
                        {
                            Reveal_Path(Program_Paths.ZIP_Root, false);
                        }
                        else
                        {
                            Reveal_Path(Session.Last_ZIP, true);
                        }

                        break;
                    case Command_Open_Program:
                        Reveal_Path(Program_Paths.Program_Folder, false);
                        break;
                    case Command_Open_Calibration:
                        if (Guide::Is_Valid_Serial(Session.Serial))
                        {
                            Reveal_Path(Program_Paths.Diagnostics_Root / Session.Serial / L"Calibration", false);
                        }

                        break;
                    case Command_View_Sector:
                        Show_Sector();
                        break;
                    case Command_Copy_Log:
                        SendMessageW(Main_Controls.Log_View, EM_SETSEL, WPARAM(0), LPARAM(-1));
                        SendMessageW(Main_Controls.Log_View, WM_COPY, 0, 0);
                        SendMessageW(Main_Controls.Log_View, EM_SETSEL, WPARAM(-1), LPARAM(-1));
                        break;
                    case Command_Open_Session:
                        Reveal_Path(Session.Folder, false);
                        break;
                    case Command_Start_Guided_Check:
                    {
                        Start_Operation([]() { Guided_Check(); }, true);
                        break;
                    }

                    case Command_Start_Guided_Update:
                    {
                        Start_Operation(Guided_Update, true);
                        break;
                    }

                    case Command_Start_Full_Scope_Update:
                    {
                        Start_Operation(Guided_Full_Scope_Update, true);
                        break;
                    }

                    case Command_Prepare_Calibration:
                    {
                        auto Path = Known_Calibration_Firmware();
                        if (Path.empty())
                        {
                            Path =
                                Pick_File(L"Minimal Calibration Firmware (*.bin)\0*.bin\0",
                                          Loaded_Data.Firmware_Path.empty() ? Program_Paths.Output_Root
                                                                            : Loaded_Data.Firmware_Path.parent_path());
                        }

                        if (!Path.empty())
                        {
                            Start_Operation([Path]() { Prepare_Calibration_Plan(Path); });
                        }

                        break;
                    }

                    case Command_Upload_Verified:
                    {
                        if (!Workflow.Plan_Ready || !Workflow.Live_Capture ||
                            Loaded_Data.Firmware_Hash == Known_Scope_SHA)
                        {
                            break;
                        }

                        fs::path Recovery_Path = Stock_Recovery_Path();
                        if (Loaded_Data.Firmware_Hash == Known_Minimal_SHA && !fs::is_regular_file(Recovery_Path))
                        {
                            Recovery_Path = Pick_File(L"Original Stock V1.2.0 (*.bin)\0*.bin\0",
                                                      Loaded_Data.Firmware_Path.parent_path());
                            if (Recovery_Path.empty())
                            {
                                break;
                            }
                        }

                        const std::wstring Description = Loaded_Data.Firmware_Hash == Known_Stock_SHA
                                                             ? L"Original Factory V1.2.0 Recovery"
                                                             : L"Minimal Calibration-readback Patch";
                        const std::wstring Warning =
                            L"PHYSICAL FIRMWARE UPDATE - " + Description + L"\n\nTarget USB Serial: " + Session.Serial +
                            L". Confirm The Physical Meter Is A FNIRSI 2C53T Of The Compatible V1.2.0 Firmware Family, "
                            L"With No Incompatible Board Revision. If Unsure, Select No. This Replaces Its MCU "
                            L"Application And Could Make It Unusable.\n\nDisconnect ALL Measurement Leads. Charge "
                            L"Battery. Close All IAP Explorer Windows. Never Unplug USB During Programming.\n\nPerform "
                            L"One Confirmed Application Update?";
                        if (MessageBoxW(Window, Warning.c_str(), L"Confirm Physical Firmware Upload",
                                        MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) == IDYES)
                        {
                            Start_Operation(
                                [Recovery_Path]()
                                {
                                    Record_Compatibility_Confirmation();
                                    Flash_Approved_Image(Recovery_Path);
                                });
                        }

                        break;
                    }

                    case Command_Backup_Verify:
                    {
                        Start_Operation([]() { Guided_Check(); }, true);
                        break;
                    }
                }
            }
            catch (const std::exception& Exception)
            {
                Append_Log_View(L"STOP: " + Wide_Text(Exception.what()));
            }

            return 0;
        case WM_CLOSE:
            if (Workflow.Busy)
            {
                MessageBoxW(Window,
                            L"An Operation Is In Progress. Cancel Wait Is Available During Detection; Never Interrupt "
                            L"A Firmware Write.",
                            App_Title, MB_ICONINFORMATION);
                return 0;
            }

            DestroyWindow(Window);
            return 0;
        case WM_DESTROY:
            if (Main_Controls.Device_Notification)
            {
                UnregisterDeviceNotification(Main_Controls.Device_Notification);
            }

            if (Main_Controls.Fixed_Font)
            {
                DeleteObject(Main_Controls.Fixed_Font);
            }

            KillTimer(Window, Clock_Timer);
            if (Main_Controls.Status_Font)
            {
                DeleteObject(Main_Controls.Status_Font);
            }

            if (Main_Controls.Guide_Font)
            {
                DeleteObject(Main_Controls.Guide_Font);
            }

            PostQuitMessage(0);
            return 0;
    }

    return DefWindowProcW(Window, Message, Word_Parameter, Long_Parameter);
}
} // namespace

// Initialize COM, Local Settings And Common Controls, Then Run The Windows Message Loop
int WINAPI wWinMain(HINSTANCE Instance, HINSTANCE, PWSTR, int Show)
{
    try
    {
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        Initialize_Settings();
        INITCOMMONCONTROLSEX Controls{sizeof(Controls), ICC_PROGRESS_CLASS};
        InitCommonControlsEx(&Controls);
        WNDCLASSW Window_Class{};
        Window_Class.lpfnWndProc = Window_Procedure;
        Window_Class.hInstance = Instance;
        Window_Class.lpszClassName = L"EliteFNIRSIFirmwareManager";
        Window_Class.hIcon = LoadIconW(Instance, MAKEINTRESOURCEW(PROGRAM_ICON_ID));
        Window_Class.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        Window_Class.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
        if (!RegisterClassW(&Window_Class))
        {
            return 1;
        }

        HWND Window = CreateWindowExW(WS_EX_COMPOSITED, Window_Class.lpszClassName, App_Title,
                                      WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT, 1300, 850,
                                      nullptr, nullptr, Instance, nullptr);
        if (!Window)
        {
            return 1;
        }

        ShowWindow(Window, Show);
        UpdateWindow(Window);
        Elite::Manager::Show_Splash_Screen(Instance, Window, App_Version, Splash_Milliseconds);
        MSG Message{};
        while (GetMessageW(&Message, nullptr, 0, 0) > 0)
        {
            if (Message.message == WM_KEYDOWN && Message.wParam == VK_F1 &&
                (Message.hwnd == Window || IsChild(Window, Message.hwnd)))
            {
                Open_Help_Manual();
                continue;
            }

            TranslateMessage(&Message);
            DispatchMessageW(&Message);
        }

        CoUninitialize();
        return static_cast<int>(Message.wParam);
    }
    catch (const std::exception& Exception)
    {
        MessageBoxW(nullptr, Wide_Text(Exception.what()).c_str(), App_Title, MB_ICONERROR);
        return 1;
    }
}
