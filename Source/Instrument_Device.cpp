// Elite FNIRSI Firmware Manager | Instrument_Device.cpp
// Windows Device Enumeration, Read-Only IAP Capture And Restricted Physical Transfer
// Storage Identity And Live Snapshot Validation Are Required Before The Write Path

#define NOMINMAX
#include <windows.h>
#include <setupapi.h>
#include <cfgmgr32.h>
#include <ntddstor.h>
#include <ntddscsi.h>
#include <winioctl.h>
#include "Instrument_Device.h"
#include <algorithm>
#include <cstddef>
#include <cwctype>
#include <iomanip>
#include <iterator>
#include <cwchar>
#include <sstream>
#include <stdexcept>
#pragma comment(lib, "setupapi.lib")
#pragma comment(lib, "cfgmgr32.lib")

namespace Elite::Device
{

namespace
{

// Disk Interface Class Used To Identify The Storage Target; Never Infer It From A Drive Letter
constexpr GUID Disk_Interface_GUID = {0x53f56307, 0xb6bf, 0x11d0, {0x94, 0xf2, 0x00, 0xa0, 0xc9, 0x1e, 0xfb, 0x8b}};

// Owns A Windows Storage Handle And Closes It When The Scope Ends
struct Owned_Handle
{
    HANDLE Value = INVALID_HANDLE_VALUE;

    // Take Ownership Of The Supplied Handle
    explicit Owned_Handle(HANDLE Handle) : Value(Handle)
    {
    }

    // Close The Owned Handle Before Leaving Scope
    ~Owned_Handle()
    {
        if (Value != INVALID_HANDLE_VALUE) CloseHandle(Value);
    }

    Owned_Handle(const Owned_Handle&) = delete;
    Owned_Handle& operator=(const Owned_Handle&) = delete;

    // Check The Win32 Invalid-Handle Sentinel
    bool Is_Valid() const
    {
        return Value != INVALID_HANDLE_VALUE;
    }
};

// Owns The SetupAPI Device Information Set Returned By Windows Enumeration
struct Device_Set
{
    HDEVINFO Value;

    // Release The SetupAPI Enumeration Set
    ~Device_Set()
    {
        if (Value != INVALID_HANDLE_VALUE) SetupDiDestroyDeviceInfoList(Value);
    }
};

// Page-Aligned Temporary Buffer For Direct SCSI Transfer Requests
struct Aligned_Buffer
{
    unsigned char* Data =
        static_cast<unsigned char*>(VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));

    // Release The Page-Aligned Memory Allocated For SCSI
    ~Aligned_Buffer()
    {
        if (Data) VirtualFree(Data, 0, MEM_RELEASE);
    }
};

// Normalize Windows Instance IDs For Exact Case-Insensitive Identity Checks
std::wstring Upper_Case(std::wstring Value)
{
    std::transform(Value.begin(), Value.end(), Value.begin(),
                   [](wchar_t Character) { return static_cast<wchar_t>(std::towupper(Character)); });
    return Value;
}

// Walk Parent Device Nodes To Identify The Physical Stock USB Root Serial
std::wstring Stock_Ancestor_Serial(DEVINST Current)
{
    for (unsigned Depth = 0; Depth < 16; Depth++)
    {
        wchar_t Instance[512]{};
        if (CM_Get_Device_IDW(Current, Instance, 512, 0) == CR_SUCCESS)
        {
            auto Serial = Guided::Serial_From_USB_Instance(Upper_Case(Instance), false);
            if (!Serial.empty()) return Serial;
        }
        DEVINST Parent;
        if (CM_Get_Parent(&Parent, Current, 0) != CR_SUCCESS) break;
        Current = Parent;
    }
    return {};
}

// Format SCSI Sense Or Other Diagnostic Bytes Without Changing The Device
std::wstring HEX_Text(const unsigned char* Data, size_t Length)
{
    std::wostringstream Stream;
    Stream << std::hex << std::setfill(L'0');
    for (size_t Index = 0; Index < Length; Index++)
        Stream << std::setw(2) << unsigned(Data[Index]);
    return Stream.str();
}

// Translate A Windows Error Code Into A Readable Diagnostic String
std::wstring Error_Text(DWORD Error)
{
    wchar_t* Buffer = nullptr;
    FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr,
                   Error, 0, reinterpret_cast<LPWSTR>(&Buffer), 0, nullptr);
    std::wstring Message = Buffer ? Buffer : L"";
    if (Buffer) LocalFree(Buffer);
    while (!Message.empty() && (Message.back() == L'\r' || Message.back() == L'\n'))
        Message.pop_back();
    return L"Win32 " + std::to_wstring(Error) + L" " + Message;
}

// Require The Expected Virtual IAP Disk Size And Logical Sector Size
bool Validate_Geometry(HANDLE Handle, const Log_Callback& Write_Log)
{
    alignas(DISK_GEOMETRY_EX) unsigned char Buffer[1024]{};
    DWORD Returned = 0;
    if (!DeviceIoControl(Handle, IOCTL_DISK_GET_DRIVE_GEOMETRY_EX, nullptr, 0, Buffer, sizeof(Buffer), &Returned,
                         nullptr))
    {
        const DWORD Error = GetLastError();
        Write_Log(L"Geometry failed: " + Error_Text(Error));
        return false;
    }
    auto Geometry = reinterpret_cast<const DISK_GEOMETRY_EX*>(Buffer);
    Write_Log(L"Geometry: " + std::to_wstring(Geometry->DiskSize.QuadPart) + L" bytes; sector " +
              std::to_wstring(Geometry->Geometry.BytesPerSector));
    return Geometry->DiskSize.QuadPart == IAP::Disk_Bytes && Geometry->Geometry.BytesPerSector == IAP::Sector_Size;
}

// Pass-Through Request And Associated SCSI Sense Buffer
struct SCSI_Packet
{
    SCSI_PASS_THROUGH_DIRECT Command;
    ULONG Padding;
    UCHAR Sense[32];
};

// Issue Only Whitelisted Read-Only SCSI Commands Through The Validated Handle
bool Read_Only_SCSI(HANDLE Handle, UCHAR Opcode, DWORD LBA, UCHAR* Data, DWORD Length, const Log_Callback& Write_Log,
                    bool Verbose)
{
    // Intentional Whitelist - Windows Requires R/W Access For This IOCTL But
    // Every Permitted Command Below Only Returns Data FROM The Instrument
    if (!((Opcode == 0x12 && Length == 36) || (Opcode == 0x25 && Length == 8) ||
          (Opcode == 0x28 && Length == IAP::Sector_Size && LBA < IAP::Sector_Count)))
        return false;
    SCSI_Packet Packet{};
    auto& Command = Packet.Command;
    Command.Length = sizeof(Command);
    Command.CdbLength = Opcode == 0x12 ? 6 : 10;
    Command.SenseInfoLength = sizeof(Packet.Sense);
    Command.DataIn = SCSI_IOCTL_DATA_IN;
    Command.DataTransferLength = Length;
    Command.TimeOutValue = 8;
    Command.DataBuffer = Data;
    Command.SenseInfoOffset = offsetof(SCSI_Packet, Sense);
    Command.Cdb[0] = Opcode;
    if (Opcode == 0x12) Command.Cdb[4] = static_cast<UCHAR>(Length);
    if (Opcode == 0x28)
    {
        Command.Cdb[2] = UCHAR(LBA >> 24);
        Command.Cdb[3] = UCHAR(LBA >> 16);
        Command.Cdb[4] = UCHAR(LBA >> 8);
        Command.Cdb[5] = UCHAR(LBA);
        Command.Cdb[8] = 1;
    }
    DWORD Returned = 0;
    const BOOL Passed = DeviceIoControl(Handle, IOCTL_SCSI_PASS_THROUGH_DIRECT, &Packet, sizeof(Packet), &Packet,
                                        sizeof(Packet), &Returned, nullptr);
    const DWORD Error = Passed ? 0 : GetLastError();
    const bool Success = Passed && Command.ScsiStatus == 0 && Command.DataTransferLength == Length;
    if (Verbose || !Success)
    {
        Write_Log(L"SCSI 0x" + HEX_Text(&Opcode, 1) + L" LBA=" + std::to_wstring(LBA) + L" " +
                  (Success ? L"PASS" : L"FAIL") + L" status=" + std::to_wstring(Command.ScsiStatus) + L" transfer=" +
                  std::to_wstring(Command.DataTransferLength) + L" " + Error_Text(Error) + L" sense=" +
                  HEX_Text(Packet.Sense, sizeof(Packet.Sense)));
    }
    return Success;
}

// Decode A Big-Endian 32-Bit Value From A SCSI Response
std::uint32_t Read_Big_Endian_U32(const unsigned char* Source)
{
    return (std::uint32_t(Source[0]) << 24) | (std::uint32_t(Source[1]) << 16) | (std::uint32_t(Source[2]) << 8) |
           Source[3];
}

// Require A Volume Consisting Of One Extent On The Expected Disk
bool Extent_Matches(HANDLE Handle, DWORD Disk_Number)
{
    alignas(VOLUME_DISK_EXTENTS) BYTE Buffer[1024]{};
    DWORD Returned = 0;
    if (!DeviceIoControl(Handle, IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS, nullptr, 0, Buffer, sizeof(Buffer), &Returned,
                         nullptr))
        return false;
    if (Returned < sizeof(VOLUME_DISK_EXTENTS)) return false;
    const auto* Extents = reinterpret_cast<const VOLUME_DISK_EXTENTS*>(Buffer);
    return Extents->NumberOfDiskExtents == 1 && Extents->Extents[0].DiskNumber == Disk_Number &&
           Extents->Extents[0].StartingOffset.QuadPart >= 0 && Extents->Extents[0].ExtentLength.QuadPart > 0 &&
           static_cast<unsigned long long>(Extents->Extents[0].StartingOffset.QuadPart) +
                   static_cast<unsigned long long>(Extents->Extents[0].ExtentLength.QuadPart) <=
               IAP::Disk_Bytes;
}

// Owns The Windows Volume Enumeration Handle
struct Volume_Enumeration
{
    HANDLE Value = INVALID_HANDLE_VALUE;

    // Close The Volume Enumeration Handle
    ~Volume_Enumeration()
    {
        if (Value != INVALID_HANDLE_VALUE) FindVolumeClose(Value);
    }
};

// Identify The Uniquely Matching IAP Volume Before Any Lock Or Dismount
std::wstring Find_IAP_Volume(DWORD Disk_Number, const Log_Callback& Write_Log)
{
    if (Disk_Number == 0xffffffff)
        throw std::runtime_error("Target disk number not known: cannot safely lock its volume.");
    wchar_t Name[MAX_PATH]{};
    Volume_Enumeration Enumeration{FindFirstVolumeW(Name, MAX_PATH)};
    if (Enumeration.Value == INVALID_HANDLE_VALUE) throw std::runtime_error("Cannot enumerate mounted volumes.");
    std::vector<std::wstring> Found;
    for (;;)
    {
        std::wstring Root = Name, Path = Root;
        if (!Path.empty() && Path.back() == L'\\') Path.pop_back();
        Owned_Handle Candidate(
            CreateFileW(Path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr));
        if (Candidate.Is_Valid() && Extent_Matches(Candidate.Value, Disk_Number))
        {
            wchar_t Label[256]{};
            if (!GetVolumeInformationW(Root.c_str(), Label, 256, nullptr, nullptr, nullptr, nullptr, 0) ||
                Upper_Case(Label) != L"IAP")
                throw std::runtime_error("Target volume cannot be confirmed as IAP.");
            Found.push_back(Path);
        }
        if (!FindNextVolumeW(Enumeration.Value, Name, MAX_PATH))
        {
            if (GetLastError() != ERROR_NO_MORE_FILES)
                throw std::runtime_error("Volume enumeration incomplete; refusing upload.");
            break;
        }
    }
    if (Found.size() != 1)
        throw std::runtime_error("Exactly one IAP volume mapped to the validated disk is required; close Explorer and "
                                 "reconnect if necessary.");
    Write_Log(L"Validated IAP volume: " + Found.front());
    return Found.front();
}

// List Drive Letter Or Mount Paths For Operator Reference Only
std::wstring Volume_Mount_Paths(const std::wstring& Volume_Path)
{
    const auto Root = Volume_Path + L"\\";
    wchar_t Paths[1024]{};
    DWORD Required = 0;

    if (!GetVolumePathNamesForVolumeNameW(Root.c_str(), Paths, static_cast<DWORD>(std::size(Paths)), &Required))
        return L"(mount path unavailable)";

    std::wstring Result;
    for (const wchar_t* Item = Paths; *Item; Item += std::wcslen(Item) + 1)
    {
        if (!Result.empty()) Result += L", ";
        Result += Item;
    }

    return Result.empty() ? L"(no drive letter)" : Result;
}

// Send One Permitted Sector From The Staged Plan; Never Retry Automatically
bool Write_Single_Sector(HANDLE Handle, DWORD LBA, const IAP::Byte_Array& Staged, UCHAR* Aligned,
                         const Log_Callback& Write_Log)
{
    // No Generic Write Interface - Never Write The Boot Sector, Reserved
    // Sectors, Unrelated Directory Sectors, Or Data Beyond The Approved App
    if (!(LBA == 6 || LBA == 7 || LBA == 8 ||
          (LBA >= IAP::Factory_First_Payload_LBA && LBA <= IAP::Factory_Last_Payload_LBA)))
        return false;
    std::copy_n(Staged.begin() + size_t(LBA) * IAP::Sector_Size, IAP::Sector_Size, Aligned);
    SCSI_Packet Packet{};
    auto& Command = Packet.Command;
    Command.Length = sizeof(Command);
    Command.CdbLength = 10;
    Command.SenseInfoLength = sizeof(Packet.Sense);
    Command.DataIn = SCSI_IOCTL_DATA_OUT;
    Command.DataTransferLength = IAP::Sector_Size;
    Command.TimeOutValue = 30;
    Command.DataBuffer = Aligned;
    Command.SenseInfoOffset = offsetof(SCSI_Packet, Sense);
    Command.Cdb[0] = 0x2a;
    Command.Cdb[2] = UCHAR(LBA >> 24);
    Command.Cdb[3] = UCHAR(LBA >> 16);
    Command.Cdb[4] = UCHAR(LBA >> 8);
    Command.Cdb[5] = UCHAR(LBA);
    Command.Cdb[8] = 1;
    DWORD Returned = 0;
    const BOOL Passed = DeviceIoControl(Handle, IOCTL_SCSI_PASS_THROUGH_DIRECT, &Packet, sizeof(Packet), &Packet,
                                        sizeof(Packet), &Returned, nullptr);
    const DWORD Error = Passed ? 0 : GetLastError();
    const bool Acknowledged = Passed && Command.ScsiStatus == 0 && Command.DataTransferLength == IAP::Sector_Size;
    Write_Log(L"WRITE(10) LBA=" + std::to_wstring(LBA) + L" " + (Acknowledged ? L"ACK" : L"NOT ACKNOWLEDGED") +
              L" status=" + std::to_wstring(Command.ScsiStatus) + L" transfer=" +
              std::to_wstring(Command.DataTransferLength) + L" " + Error_Text(Error) + L" sense=" +
              HEX_Text(Packet.Sense, sizeof(Packet.Sense)));
    return Acknowledged;
}

} // namespace

// Collect USB Evidence And Serials; Mark Incomplete Or Inconsistent Identity Conservatively
Guided::USB_Evidence Probe_USB(const Log_Callback& Write_Log)
{
    Guided::USB_Evidence Evidence;
    bool Custom_USB_Parent = false;
    Device_Set Devices{SetupDiGetClassDevsW(nullptr, nullptr, nullptr, DIGCF_PRESENT | DIGCF_ALLCLASSES)};
    if (Devices.Value == INVALID_HANDLE_VALUE)
    {
        Evidence.Complete = false;
        Write_Log(L"Device enumeration failed: " + Error_Text(GetLastError()));
        return Evidence;
    }
    for (DWORD Index = 0;; ++Index)
    {
        SP_DEVINFO_DATA Info{};
        Info.cbSize = sizeof(Info);
        if (!SetupDiEnumDeviceInfo(Devices.Value, Index, &Info))
        {
            if (GetLastError() != ERROR_NO_MORE_ITEMS) Evidence.Complete = false;
            break;
        }
        wchar_t Instance[2048]{};
        if (!SetupDiGetDeviceInstanceIdW(Devices.Value, &Info, Instance, 2048, nullptr))
        {
            Evidence.Complete = false;
            continue;
        }
        const std::wstring Instance_ID = Upper_Case(Instance);
        const bool Stock = Instance_ID.rfind(L"USB\\VID_2E3C&PID_5720\\", 0) == 0;
        const bool HID_USB = Instance_ID.rfind(L"USB\\VID_1209&PID_0001\\", 0) == 0;
        const bool HID_Child = Instance_ID.rfind(L"HID\\VID_1209&PID_0001", 0) == 0;
        const bool IAP = Instance_ID.rfind(L"USBSTOR\\DISK&VEN_AT32&PROD_MSC_IAP", 0) == 0;
        const bool Sharing = Instance_ID.rfind(L"USBSTOR\\DISK&VEN_AT32&PROD_DISK0", 0) == 0;
        if (!IAP && !Sharing && !Stock && !HID_USB && !HID_Child) continue;
        std::wstring Serial;
        if (Stock || HID_USB)
            Serial = Guided::Serial_From_USB_Instance(Instance_ID, HID_USB);
        else if (IAP || Sharing)
        {
            Serial = Guided::Serial_From_Storage_Instance(Instance_ID, IAP);
            if (Serial.empty() || Stock_Ancestor_Serial(Info.DevInst) != Serial)
            {
                Evidence.Identity_Uncertain = true;
                Serial.clear();
            }
        }
        if (!Serial.empty())
            Evidence.Serials.insert(Serial);
        else if (!HID_Child)
            Evidence.Identity_Uncertain = true;
        if (HID_USB && !Serial.empty()) Custom_USB_Parent = true;
        ULONG Status = 0, Problem = 0;
        const CONFIGRET Result = CM_Get_DevNode_Status(&Status, &Problem, Info.DevInst, 0);
        Write_Log(L"USB node: " + std::wstring(Instance) +
                  (Result == CR_SUCCESS
                       ? L" | status=" + std::to_wstring(Status) + L" problem=" + std::to_wstring(Problem)
                       : L" | status unavailable"));
        Evidence.IAP |= IAP;
        Evidence.Sharing |= Sharing;
        Evidence.Stock_USB |= Stock;
        Evidence.HID_Candidate |= HID_USB || HID_Child;
        if (Result != CR_SUCCESS || Problem != 0) Evidence.Identity_Uncertain = true;
    }
    if (Evidence.HID_Candidate && !Custom_USB_Parent) Evidence.Identity_Uncertain = true;
    return Evidence;
}

// Enumerate And Validate Exactly One Physical IAP Interface For The Intended Serial
Device_Target Detect_IAP(const Log_Callback& Write_Log, const std::wstring& Expected_Serial)
{
    const auto Evidence = Probe_USB(Write_Log);
    const auto Serial = Guided::Unique_Serial(Evidence);
    if (Guided::Classify(Evidence) != Guided::USB_Mode::IAP || !Guided::Matches_Bound_Serial(Evidence, Expected_Serial))
    {
        Write_Log(L"Rejected IAP: " + std::wstring(Guided::Describe(Guided::Classify(Evidence))) +
                  L"; unique expected instrument required.");
        return {};
    }
    Device_Set Devices{
        SetupDiGetClassDevsW(&Disk_Interface_GUID, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE)};
    if (Devices.Value == INVALID_HANDLE_VALUE)
    {
        const DWORD Error = GetLastError();
        Write_Log(L"Device enumeration failed: " + Error_Text(Error));
        return {};
    }
    std::vector<Device_Target> Candidates;
    for (DWORD Index = 0;; Index++)
    {
        SP_DEVICE_INTERFACE_DATA Interface_Data{};
        Interface_Data.cbSize = sizeof(Interface_Data);
        if (!SetupDiEnumDeviceInterfaces(Devices.Value, nullptr, &Disk_Interface_GUID, Index, &Interface_Data))
        {
            const DWORD Error = GetLastError();
            if (Error != ERROR_NO_MORE_ITEMS)
            {
                Write_Log(L"Enumeration error: " + Error_Text(Error));
                return {};
            }
            break;
        }
        DWORD Required = 0;
        SetupDiGetDeviceInterfaceDetailW(Devices.Value, &Interface_Data, nullptr, 0, &Required, nullptr);
        if (!Required) continue;
        std::vector<unsigned char> Storage(Required);
        auto Detail = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(Storage.data());
        Detail->cbSize = sizeof(*Detail);
        SP_DEVINFO_DATA Device_Info{};
        Device_Info.cbSize = sizeof(Device_Info);
        if (!SetupDiGetDeviceInterfaceDetailW(Devices.Value, &Interface_Data, Detail, Required, nullptr, &Device_Info))
            continue;
        const std::wstring Path = Detail->DevicePath, Upper = Upper_Case(Path);
        if (Upper.find(L"USBSTOR#DISK&VEN_AT32&PROD_MSC_IAP&REV_2.00#") == std::wstring::npos) continue;
        if (Upper.find(L"#" + Serial + L"&0#") == std::wstring::npos ||
            Stock_Ancestor_Serial(Device_Info.DevInst) != Serial)
        {
            Write_Log(L"Rejected candidate: USB ancestor/interface serial mismatch.");
            continue;
        }
        Owned_Handle Handle(
            CreateFileW(Path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr));
        if (!Handle.Is_Valid())
        {
            const DWORD Error = GetLastError();
            Write_Log(L"Metadata open failed: " + Error_Text(Error));
            continue;
        }
        if (!Validate_Geometry(Handle.Value, Write_Log)) continue;
        STORAGE_DEVICE_NUMBER Number{};
        DWORD Bytes = 0;
        Device_Target Candidate{Path, Serial, 0xffffffff};
        if (DeviceIoControl(Handle.Value, IOCTL_STORAGE_GET_DEVICE_NUMBER, nullptr, 0, &Number, sizeof(Number), &Bytes,
                            nullptr))
            Candidate.Disk_Number = Number.DeviceNumber;
        if (Candidate.Disk_Number == 0xffffffff)
        {
            Write_Log(L"Rejected IAP candidate without a validated disk number.");
            continue;
        }
        Candidates.push_back(Candidate);
    }
    if (Candidates.size() != 1)
    {
        Write_Log(L"No unique matching IAP target. Matches: " + std::to_wstring(Candidates.size()));
        return {};
    }
    const auto& Target = Candidates.front();
    Write_Log(L"Validated FNIRSI IAP; serial " + Target.Serial_Number + L"; disk " +
              std::to_wstring(Target.Disk_Number));
    Write_Log(L"Interface: " + Target.Interface_Path);
    return Target;
}

// Read The Entire Virtual Disk Or Return A Partial Capture With Explicit Status
IAP_Capture Capture_IAP(const Device_Target& Requested, const Log_Callback& Write_Log,
                        const Progress_Callback& Progress)
{
    // Re-Enumerate Just Before Opening; No Disk-Number Based Path Is Ever Opened
    const Device_Target Target = Detect_IAP(Write_Log, Requested.Serial_Number);
    if (Target.Interface_Path.empty() || Target.Interface_Path != Requested.Interface_Path ||
        Target.Serial_Number != Requested.Serial_Number || Target.Disk_Number != Requested.Disk_Number)
        throw std::runtime_error("Target changed or disappeared.");
    Aligned_Buffer Buffer;
    if (!Buffer.Data) throw std::runtime_error("Aligned buffer allocation failed.");
    Owned_Handle Native(CreateFileW(Target.Interface_Path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                    nullptr, OPEN_EXISTING, 0, nullptr));
    const bool Native_Passed = Native.Is_Valid() && Validate_Geometry(Native.Value, Write_Log);
    if (!Native.Is_Valid())
    {
        const DWORD Error = GetLastError();
        Write_Log(L"Read handle open failed: " + Error_Text(Error));
    }
    Owned_Handle SCSI_Handle(CreateFileW(Target.Interface_Path.c_str(), GENERIC_READ | GENERIC_WRITE,
                                         FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr));
    // Open Only A Previously Validated Interface - No Writes, Locks, Or Dismounts
    bool SCSI_Passed = false;
    IAP::Byte_Array SCSI_First_Sector;
    if (SCSI_Handle.Is_Valid() && Validate_Geometry(SCSI_Handle.Value, Write_Log))
    {
        Write_Log(L"SCSI diagnostic handle: read-only command whitelist.");
        if (Read_Only_SCSI(SCSI_Handle.Value, 0x12, 0, Buffer.Data, 36, Write_Log, true))
            Write_Log(L"INQUIRY response: " + HEX_Text(Buffer.Data, 36));
        if (Read_Only_SCSI(SCSI_Handle.Value, 0x25, 0, Buffer.Data, 8, Write_Log, true))
        {
            const DWORD Last_LBA = Read_Big_Endian_U32(Buffer.Data), Sector_Size = Read_Big_Endian_U32(Buffer.Data + 4);
            Write_Log(L"READ CAPACITY: last LBA " + std::to_wstring(Last_LBA) + L"; bytes/sector " +
                      std::to_wstring(Sector_Size));
            SCSI_Passed = Last_LBA == IAP::Sector_Count - 1 && Sector_Size == IAP::Sector_Size;
        }
        if (SCSI_Passed)
        {
            SCSI_Passed = Read_Only_SCSI(SCSI_Handle.Value, 0x28, 0, Buffer.Data, IAP::Sector_Size, Write_Log, true);
            if (SCSI_Passed) SCSI_First_Sector.assign(Buffer.Data, Buffer.Data + IAP::Sector_Size);
        }
    }
    else
    {
        Write_Log(L"SCSI access unavailable; trying validated ReadFile path.");
    }
    IAP_Capture Capture;
    Capture.Bytes.reserve(static_cast<size_t>(IAP::Disk_Bytes));
    bool Use_SCSI = !Native_Passed;
    for (DWORD LBA = 0; LBA < IAP::Sector_Count; LBA++)
    {
        bool Success = false;
        if (!Use_SCSI)
        {
            DWORD Returned = 0;
            // Sequential ReadFile Starts At LBA Zero, Exactly As The Proven V1.0.0.2 Path
            Success = ReadFile(Native.Value, Buffer.Data, IAP::Sector_Size, &Returned, nullptr) &&
                      Returned == IAP::Sector_Size;
            if (!Success)
            {
                const DWORD Error = GetLastError();
                Write_Log(L"ReadFile failed at LBA " + std::to_wstring(LBA) + L": " + Error_Text(Error) + L"; bytes " +
                          std::to_wstring(Returned));
                Use_SCSI = true;
            }
            else if (LBA == 0)
            {
                Write_Log(L"ReadFile LBA 0 PASS.");
                if (!SCSI_First_Sector.empty())
                {
                    const bool Same = std::equal(SCSI_First_Sector.begin(), SCSI_First_Sector.end(), Buffer.Data);
                    Write_Log(Same ? L"LBA 0 ReadFile and SCSI data agree."
                                   : L"LBA 0 methods disagree; SCSI fallback disabled.");
                    if (!Same) SCSI_Passed = false;
                }
            }
        }
        if (Use_SCSI)
            Success = SCSI_Passed &&
                      Read_Only_SCSI(SCSI_Handle.Value, 0x28, LBA, Buffer.Data, IAP::Sector_Size, Write_Log, LBA == 0);
        if (!Success)
        {
            Write_Log(L"Capture stopped at LBA " + std::to_wstring(LBA) + L"; partial snapshot only.");
            break;
        }
        Capture.Bytes.insert(Capture.Bytes.end(), Buffer.Data, Buffer.Data + IAP::Sector_Size);
        if (LBA % 32 == 0 || LBA + 1 == IAP::Sector_Count) Progress(LBA + 1, IAP::Sector_Count);
    }
    Capture.Complete = Capture.Bytes.size() == IAP::Disk_Bytes;
    Capture.Method = Use_SCSI ? L"ReadFile / SCSI fallback" : L"ReadFile";
    Write_Log(L"Captured " + std::to_wstring(Capture.Bytes.size()) + L" bytes using " + Capture.Method);
    Write_Log(L"No device write commands issued.");
    return Capture;
}

// Revalidate The Target And Plan, Lock The Matching Volume, And Send The Approved Sequence
Upload_Result Upload_IAP(const Device_Target& Requested, const IAP::Byte_Array& Snapshot,
                         const IAP::Byte_Array& Firmware, const IAP::Transfer_Simulation& Plan,
                         const Log_Callback& Write_Log, const Progress_Callback& Progress,
                         const Lock_Retry_Callback& Retry_Lock, const Begin_Write_Callback& Begin_Write)
{
    if (!IAP::Validate_Physical_Plan(Snapshot, Firmware, Plan))
        throw std::runtime_error("Physical plan safety gate failed. No device writes.");
    const Device_Target Target = Detect_IAP(Write_Log, Requested.Serial_Number);
    if (Target.Interface_Path.empty() || Target.Interface_Path != Requested.Interface_Path ||
        Target.Serial_Number != Requested.Serial_Number || Target.Disk_Number != Requested.Disk_Number)
        throw std::runtime_error("Physical target changed. No device writes.");
    if (!Guided::Is_Valid_Serial(Target.Serial_Number))
        throw std::runtime_error("Invalid bound target serial. No device writes.");

    // Bind The Open Volume To The Validated Physical Disk Before Exclusive Access
    const std::wstring Volume_Path = Find_IAP_Volume(Target.Disk_Number, Write_Log);
    const auto Mount_Paths = Volume_Mount_Paths(Volume_Path);
    Write_Log(L"Target IAP mount path(s): " + Mount_Paths);

    Owned_Handle Volume(INVALID_HANDLE_VALUE);
    DWORD Returned = 0;
    Upload_Result Result;

    // Retry Only Exclusive Lock Acquisition, Never A Write Command
    for (unsigned Attempt = 1;; ++Attempt)
    {
        Result.Lock_Attempts = Attempt;
        // Validate The Same Serial, Interface, Disk Number And Volume On Every Attempt
        const auto Current = Detect_IAP(Write_Log, Requested.Serial_Number);
        if (Current.Interface_Path != Target.Interface_Path || Current.Serial_Number != Target.Serial_Number ||
            Current.Disk_Number != Target.Disk_Number || Find_IAP_Volume(Current.Disk_Number, Write_Log) != Volume_Path)
            throw std::runtime_error("IAP target changed during lock preparation. No firmware commands sent.");

        Volume.Value = CreateFileW(Volume_Path.c_str(), GENERIC_READ | GENERIC_WRITE,
                                   FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);

        if (!Volume.Is_Valid() || !Extent_Matches(Volume.Value, Target.Disk_Number))
            throw std::runtime_error("Cannot safely reopen validated IAP volume. No firmware commands sent.");

        Write_Log(L"Waiting for exclusive Windows IAP volume lock (attempt " + std::to_wstring(Attempt) +
                  L"). No firmware commands sent.");

        if (DeviceIoControl(Volume.Value, FSCTL_LOCK_VOLUME, nullptr, 0, nullptr, 0, &Returned, nullptr))
        {
            Write_Log(L"IAP volume locked exclusively.");
            break;
        }

        const DWORD Error = GetLastError();
        Write_Log(L"Volume lock failed: " + Error_Text(Error));

        // Release Our Volume Handle While Waiting For Other PC Applications To Release Access
        CloseHandle(Volume.Value);
        Volume.Value = INVALID_HANDLE_VALUE;

        const bool Retryable = Guided::Can_Retry_IAP_Lock(Error, Attempt, Result.Write_Attempted);
        const bool Requires_Operator = Attempt % Guided::IAP_Lock_Attempts_Per_Group == 0;
        if (!Retryable || (Requires_Operator && (!Retry_Lock || !Retry_Lock(Error, Mount_Paths))))
        {
            Result.Volume_Lock_Unavailable = true;
            Result.Lock_Error = Error;
            Write_Log(L"Exclusive Windows IAP lock unavailable. No firmware write commands attempted.");
            return Result;
        }

        // Leave Time For Explorer, Indexing Or Other Transient Open Handles To Clear
        Sleep(1500);
    }

    // Dismount Only The Locked Target Volume; Retain The Lock Until Transfer Ends
    if (!DeviceIoControl(Volume.Value, FSCTL_DISMOUNT_VOLUME, nullptr, 0, nullptr, 0, &Returned, nullptr))
    {
        const DWORD Error = GetLastError();
        Write_Log(L"Volume dismount failed: " + Error_Text(Error));
        throw std::runtime_error("Cannot dismount the locked IAP volume. No firmware commands sent.");
    }
    Write_Log(L"IAP volume dismounted; lock retained throughout transfer.");
    Owned_Handle Device_Entry(CreateFileW(Target.Interface_Path.c_str(), GENERIC_READ | GENERIC_WRITE,
                                          FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr));
    if (!Device_Entry.Is_Valid() || !Validate_Geometry(Device_Entry.Value, Write_Log))
        throw std::runtime_error("Upload target geometry unavailable.");
    STORAGE_DEVICE_NUMBER Number{};
    if (!DeviceIoControl(Device_Entry.Value, IOCTL_STORAGE_GET_DEVICE_NUMBER, nullptr, 0, &Number, sizeof(Number),
                         &Returned, nullptr) ||
        Number.DeviceNumber != Target.Disk_Number)
        throw std::runtime_error("Upload handle disk identity mismatch.");
    Aligned_Buffer Buffer;
    if (!Buffer.Data) throw std::runtime_error("Aligned transfer buffer allocation failed.");
    if (!Read_Only_SCSI(Device_Entry.Value, 0x25, 0, Buffer.Data, 8, Write_Log, true) ||
        Read_Big_Endian_U32(Buffer.Data) != IAP::Sector_Count - 1 ||
        Read_Big_Endian_U32(Buffer.Data + 4) != IAP::Sector_Size)
        throw std::runtime_error("SCSI geometry changed. No firmware commands sent.");
    // Inspect Every Metadata Sector And Every Payload Sector Involved In This
    // Plan AFTER The Lock, Detecting Changes Since The Verified Capture
    auto Check_Sector = [&](DWORD LBA)
    {
        if (!Read_Only_SCSI(Device_Entry.Value, 0x28, LBA, Buffer.Data, IAP::Sector_Size, Write_Log, false) ||
            !std::equal(Buffer.Data, Buffer.Data + IAP::Sector_Size, Snapshot.begin() + size_t(LBA) * IAP::Sector_Size))
            throw std::runtime_error(
                "IAP contents no longer match the verified snapshot after locking. No firmware commands sent.");
    };
    for (DWORD LBA = 0; LBA < 16; LBA++)
        Check_Sector(LBA);
    for (const auto& Item : Plan.Proposed_Order)
        if (Item.LBA >= 16) Check_Sector(Item.LBA);
    Write_Log(L"Locked-volume preflight PASS; beginning sequential WRITE(10) commands. Do not disconnect.");

    if (Begin_Write) Begin_Write();

    // Record The Exact Count Of Acknowledged Writes And Distinguish The Final Uncertain Reply
    for (size_t Index = 0; Index < Plan.Proposed_Order.size(); Index++)
    {
        const auto LBA = Plan.Proposed_Order[Index].LBA;
        Result.Write_Attempted = true;
        if (!Write_Single_Sector(Device_Entry.Value, LBA, Plan.Staged_Image, Buffer.Data, Write_Log))
        {
            Result.Final_Command_Uncertain = Index + 1 == Plan.Proposed_Order.size();
            Write_Log(Result.Final_Command_Uncertain
                          ? L"Final command not acknowledged; a reboot is possible, but installation is UNVERIFIED."
                          : L"Transfer stopped on a non-final command. Installation is UNVERIFIED. Do not retry "
                            L"automatically.");
            return Result;
        }
        Result.Acknowledged_Sectors++;
        Progress(Result.Acknowledged_Sectors, static_cast<unsigned>(Plan.Proposed_Order.size()));
    }
    Result.All_Commands_Acknowledged = true;
    Write_Log(L"All planned SCSI write commands acknowledged; actual MCU flash is NOT verified.");
    // Never Send More Write Commands Or Automatic Retries After The Last Sector
    return Result;
}
} // namespace Elite::Device
