// Elite FNIRSI Firmware Manager | HID_Readback.cpp
// Native Windows Communication With The Known Stock-Link USB HID Interface
// Only INFO And Bounded Flash READ Requests Are Implemented Here
//
// The Request, Response And INFO Handling Follows fnlink.py From The fnirsi-2c53t-remote Project
// fnirsi-2c53t-remote, Copyright (C) 2026 Gonzalo Mejías, GPL-3.0-or-later. Rewritten In C++ In 2026
// https://github.com/john-mayhem/fnirsi-2c53t-remote

#define NOMINMAX
#include <windows.h>
#include <setupapi.h>
#include <hidsdi.h>
#include <hidpi.h>
#include "HID_Readback.h"
#include <algorithm>
#include <array>
#include <cwctype>
#include <stdexcept>
#pragma comment(lib, "hid.lib")
#pragma comment(lib, "setupapi.lib")

namespace Elite::HID
{

namespace
{

// Only The Known Custom HID Identity And Report Layout Are Accepted
constexpr USHORT Expected_VID = 0x1209, Expected_PID = 0x0001;
constexpr DWORD Calibration_Address = 0x08006000, Calibration_Bytes = 4096;
constexpr DWORD Report_Bytes = 65, Maximum_Payload = 56;

// Owns One Windows HID Or Event Handle
struct Owned_Handle
{
    HANDLE Value = INVALID_HANDLE_VALUE;

    // Take Ownership Of The Supplied Handle
    explicit Owned_Handle(HANDLE Handle) : Value(Handle)
    {
    }

    // Close The Event Or Device Handle When Leaving Scope
    ~Owned_Handle()
    {
        if (Value != INVALID_HANDLE_VALUE && Value != nullptr) CloseHandle(Value);
    }

    // Reject Both Null And Invalid Handle Values
    bool Is_Valid() const
    {
        return Value != INVALID_HANDLE_VALUE && Value != nullptr;
    }

    Owned_Handle(const Owned_Handle&) = delete;
    Owned_Handle& operator=(const Owned_Handle&) = delete;
};

// Owns A SetupAPI Enumeration Set And Releases It Automatically
struct Device_Set
{
    HDEVINFO Value;

    // Release The SetupAPI Enumeration Set
    ~Device_Set()
    {
        if (Value != INVALID_HANDLE_VALUE) SetupDiDestroyDeviceInfoList(Value);
    }
};

// Normalize HID Serial And Path Strings Before Exact Comparisons
std::wstring Upper_Case(std::wstring Value)
{
    std::transform(Value.begin(), Value.end(), Value.begin(),
                   [](wchar_t Character) { return static_cast<wchar_t>(std::towupper(Character)); });
    return Value;
}

// Read The Device Serial Descriptor And Normalize Its Case
std::wstring Serial_Text(HANDLE Handle)
{
    wchar_t Serial[256]{};
    return HidD_GetSerialNumberString(Handle, Serial, sizeof(Serial)) ? Upper_Case(Serial) : L"";
}

// Check VID, PID And The Exact Validated Serial On The Opened HID Handle
bool Check_Identity(HANDLE Handle, const std::wstring& Expected_Serial)
{
    HIDD_ATTRIBUTES Attributes{};
    Attributes.Size = sizeof(Attributes);
    return HidD_GetAttributes(Handle, &Attributes) && Attributes.VendorID == Expected_VID &&
           Attributes.ProductID == Expected_PID && Guided::Is_Valid_Serial(Expected_Serial) &&
           Serial_Text(Handle) == Expected_Serial;
}

// Require The Expected Input And Output Report Lengths And Free Descriptor Resources
bool Check_Report_Size(HANDLE Handle)
{
    PHIDP_PREPARSED_DATA Data = nullptr;
    if (!HidD_GetPreparsedData(Handle, &Data)) return false;
    HIDP_CAPS Capabilities{};
    const auto Status = HidP_GetCaps(Data, &Capabilities);
    HidD_FreePreparsedData(Data);
    return Status == HIDP_STATUS_SUCCESS && Capabilities.InputReportByteLength == Report_Bytes &&
           Capabilities.OutputReportByteLength == Report_Bytes;
}

// Validated HID Interface Path Paired With Its USB Serial
struct HID_Target
{
    std::wstring Path, Serial;
};

// Locate Exactly One Matching HID Interface; Reject Ambiguity Or Mismatched Descriptors
HID_Target Find_Stock_Link(const Device::Log_Callback& Write_Log, const std::wstring& Expected = {})
{
    GUID HID_GUID{};
    HidD_GetHidGuid(&HID_GUID);
    Device_Set Devices{SetupDiGetClassDevsW(&HID_GUID, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE)};
    if (Devices.Value == INVALID_HANDLE_VALUE) throw std::runtime_error("HID enumeration failed.");
    std::vector<HID_Target> Paths;
    unsigned Potential_Interfaces = 0;
    for (DWORD Index = 0;; Index++)
    {
        SP_DEVICE_INTERFACE_DATA Interface_Data{};
        Interface_Data.cbSize = sizeof(Interface_Data);
        if (!SetupDiEnumDeviceInterfaces(Devices.Value, nullptr, &HID_GUID, Index, &Interface_Data))
        {
            if (GetLastError() != ERROR_NO_MORE_ITEMS) throw std::runtime_error("HID enumeration incomplete.");
            break;
        }
        DWORD Required = 0;
        SetupDiGetDeviceInterfaceDetailW(Devices.Value, &Interface_Data, nullptr, 0, &Required, nullptr);
        if (!Required) continue;
        std::vector<BYTE> Bytes(Required);
        auto Detail = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(Bytes.data());
        Detail->cbSize = sizeof(*Detail);
        if (!SetupDiGetDeviceInterfaceDetailW(Devices.Value, &Interface_Data, Detail, Required, nullptr, nullptr))
            continue;
        std::wstring Path = Detail->DevicePath;
        if (Upper_Case(Path).find(L"VID_1209&PID_0001") == std::wstring::npos) continue;
        ++Potential_Interfaces;
        Owned_Handle Handle(
            CreateFileW(Path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr));
        if (!Handle.Is_Valid())
        {
            Write_Log(L"Matching VID/PID HID interface detected, but metadata open failed.");
            continue;
        }
        const auto Serial = Serial_Text(Handle.Value);
        Write_Log(L"Found 1209:0001 HID serial: " + Serial);
        const bool Identity = Check_Identity(Handle.Value, Serial) && (Expected.empty() || Serial == Expected),
                   Reports = Check_Report_Size(Handle.Value);
        Write_Log(L"HID candidate: serial identity " + std::wstring(Identity ? L"PASS" : L"FAIL") +
                  L"; expected 65-byte IN/OUT reports " + (Reports ? L"PASS" : L"FAIL"));
        if (Identity && Reports) Paths.push_back({Path, Serial});
    }
    if (Paths.size() != 1 || Potential_Interfaces != 1)
        throw std::runtime_error("Expected one matching stock-link HID interface (serial and 65-byte reports). Select "
                                 "scope or meter mode, USB Sharing OFF, wait a few seconds.");
    return Paths.front();
}

// Windows HID Report Length Includes The Report ID Byte
using HID_Report = std::array<BYTE, Report_Bytes>;

// Perform An Overlapped Fixed-Size HID Transfer With A Timeout And Safe Cancellation
void Transfer(HANDLE Device_Entry, HID_Report& Report, bool Sending, DWORD Timeout)
{
    Owned_Handle Event(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    if (!Event.Is_Valid()) throw std::runtime_error("Cannot create HID I/O event.");
    OVERLAPPED Operation{};
    Operation.hEvent = Event.Value;
    DWORD Transferred = 0;
    BOOL Completed = Sending ? WriteFile(Device_Entry, Report.data(), Report_Bytes, &Transferred, &Operation)
                             : ReadFile(Device_Entry, Report.data(), Report_Bytes, &Transferred, &Operation);
    if (!Completed)
    {
        if (GetLastError() != ERROR_IO_PENDING)
            throw std::runtime_error(Sending ? "HID request send failed." : "HID response read failed.");
        const DWORD Wait = WaitForSingleObject(Event.Value, Timeout);
        if (Wait != WAIT_OBJECT_0)
        {
            CancelIoEx(Device_Entry, &Operation);
            // Keep The OVERLAPPED And Buffer Alive Until Windows Completes The Cancellation
            GetOverlappedResult(Device_Entry, &Operation, &Transferred, TRUE);
            throw std::runtime_error("HID request/response timed out or disconnected.");
        }
        Completed = GetOverlappedResult(Device_Entry, &Operation, &Transferred, FALSE);
    }
    if (!Completed || Transferred != Report_Bytes) throw std::runtime_error("Short or failed HID report.");
}

// Decode A Little-Endian 32-Bit Address From A Reply
DWORD Read_Little_Endian_U32(const BYTE* Source)
{
    return DWORD(Source[0]) | (DWORD(Source[1]) << 8) | (DWORD(Source[2]) << 16) | (DWORD(Source[3]) << 24);
}

// Read-Only Stock-Link Protocol Client - Tracks Request Sequence And Validates Each Response
class Meter_Link
{
    HANDLE Device_Entry;
    BYTE Sequence_Number = 0;

  public:
    // Use The Already Validated Device Handle; The Caller Retains Its Ownership
    explicit Meter_Link(HANDLE Device_Entry) : Device_Entry(Device_Entry)
    {
    }

    // Send An Allowed Command And Validate The Matching Response
    IAP::Byte_Array Send_Request(BYTE Command, DWORD Address, BYTE Length)
    {
        // Only INFO And Bounded READ Are Implemented - No Control, Settings
        // Generator Output, Firmware Programming, Or Other Commands Exist
        if (Command == 0x01)
        {
            if (Address || Length) throw std::runtime_error("Invalid INFO request.");
        }
        else if (Command == 0x02)
        {
            if (!Length || Length > Maximum_Payload || Address < Calibration_Address ||
                static_cast<std::uint64_t>(Address) + Length > 0x08100000ull)
                throw std::runtime_error("HID read outside allowed MCU flash range.");
        }
        else
            throw std::runtime_error("HID command not allowed.");
        HID_Report Request{};
        Request[1] = Command;
        Request[2] = ++Sequence_Number;
        Request[3] = Length;
        for (unsigned Index = 0; Index < 4; Index++)
            Request[5 + Index] = BYTE(Address >> (8 * Index));
        Transfer(Device_Entry, Request, true, 2000);
        const ULONGLONG Deadline = GetTickCount64() + 2000;
        for (;;)
        {
            const auto Now = GetTickCount64();
            if (Now >= Deadline) throw std::runtime_error("HID response timeout.");
            HID_Report Response{};
            Transfer(Device_Entry, Response, false, static_cast<DWORD>(Deadline - Now));
            if (Response[0] != 0) throw std::runtime_error("Unexpected HID report ID.");
            const BYTE Opcode = Response[1];
            if (Opcode == 0x90 || Opcode == 0xa0 || Opcode == 0xa1 || Opcode == 0xb0) continue;
            if (Opcode != (Command | 0x80) || Response[2] != Sequence_Number || Response[3] != 0 ||
                Response[4] > Maximum_Payload || Read_Little_Endian_U32(Response.data() + 5) != Address)
                throw std::runtime_error(
                    "HID response failed command, sequence, status, length, or address validation.");
            return IAP::Byte_Array(Response.begin() + 9, Response.begin() + 9 + Response[4]);
        }
    }

    // Read The Permitted Flash Region In Bounded Chunks And Report Progress
    IAP::Byte_Array Read(DWORD Address, DWORD Count, const Device::Progress_Callback& Progress = {})
    {
        IAP::Byte_Array Bytes;
        Bytes.reserve(Count);
        while (Bytes.size() < Count)
        {
            const BYTE Length =
                static_cast<BYTE>(std::min<DWORD>(Maximum_Payload, Count - static_cast<DWORD>(Bytes.size())));
            const auto Chunk = Send_Request(0x02, Address + static_cast<DWORD>(Bytes.size()), Length);
            if (Chunk.size() != Length) throw std::runtime_error("HID short flash read.");
            Bytes.insert(Bytes.end(), Chunk.begin(), Chunk.end());
            if (Progress && (Bytes.size() % 7168 == 0 || Bytes.size() == Count))
                Progress(static_cast<unsigned>(Bytes.size()), Count);
        }
        return Bytes;
    }
};
} // namespace

// Check For A Unique Matching HID Descriptor Without Issuing Flash Reads
std::wstring Probe_Stock_Link(const Device::Log_Callback& Write_Log)
{
    try
    {
        return Find_Stock_Link(Write_Log).Serial;
    }
    catch (const std::exception&)
    {
        return {};
    }
}

// Validate INFO, Read The Calibration Page Twice, And Read The Supported Application
void Read_Stock_Link(const std::wstring& Expected_Serial, std::size_t Application_Bytes,
                     const Device::Log_Callback& Write_Log, const Device::Progress_Callback& Progress,
                     const std::function<void(const IAP::Byte_Array&)>& Save_Calibration,
                     const std::function<void(const IAP::Byte_Array&)>& Verify_Application)
{
    if (Application_Bytes != 754312)
        throw std::runtime_error("Readback is limited to the supported 754,312-byte link applications.");
    if (!Guided::Is_Valid_Serial(Expected_Serial)) throw std::runtime_error("HID readback requires a bound serial.");
    const auto Evidence = Device::Probe_USB(Write_Log);
    if (!Guided::Matches_Bound_Serial(Evidence, Expected_Serial) ||
        Guided::Classify(Evidence) != Guided::USB_Mode::HID_Candidate)
        throw std::runtime_error("Expected the same unique HID instrument; no readback performed.");
    const auto Target = Find_Stock_Link(Write_Log, Expected_Serial);
    Owned_Handle Device_Entry(CreateFileW(Target.Path.c_str(), GENERIC_READ | GENERIC_WRITE,
                                          FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                                          FILE_FLAG_OVERLAPPED, nullptr));
    if (!Device_Entry.Is_Valid() || !Check_Identity(Device_Entry.Value, Expected_Serial) ||
        !Check_Report_Size(Device_Entry.Value))
        throw std::runtime_error("Cannot open and revalidate stock-link HID interface.");
    Meter_Link Link(Device_Entry.Value);

    // Validate The Application Protocol, Patch And Mode Before Reading Flash
    const auto Info = Link.Send_Request(0x01, 0, 0);
    const std::string Marker = "2C53LINK";
    if (Info.size() < 24 || !std::equal(Marker.begin(), Marker.end(), Info.begin()) || Info[8] != 1 || Info[9] != 6 ||
        Info[10] < 1 || Info[10] > 3)
        throw std::runtime_error("Unexpected stock-link protocol/patch/mode. No calibration saved.");
    Write_Log(L"HID INFO: protocol " + std::to_wstring(Info[8]) + L"; patch " + std::to_wstring(Info[9]) +
              L"; measurement mode " + std::to_wstring(Info[10]));

    // Two Independent Calibration Reads Must Agree Before Invoking The Save Callback
    const auto First = Link.Read(Calibration_Address, Calibration_Bytes);
    const auto Second = Link.Read(Calibration_Address, Calibration_Bytes);
    if (First != Second) throw std::runtime_error("Calibration readbacks differ. No calibration saved.");
    Save_Calibration(First);
    Write_Log(L"Starting actual application flash readback. Keep the instrument in the SAME measurement mode.");

    // Read Actual MCU Application Bytes Rather Than Inferring Success From A Reboot
    const auto Application = Link.Read(IAP::App_Base, static_cast<DWORD>(Application_Bytes), Progress);
    Verify_Application(Application);
}
} // namespace Elite::HID
