// Elite FNIRSI Firmware Manager | Instrument_Device.h
// Public Device Contracts For USB Enumeration, Capture And Restricted Upload

#pragma once
#include "IAP_Image.h"
#include "Guided_Support.h"
#include <functional>
#include <string>

namespace Elite::Device
{
using Log_Callback = std::function<void(const std::wstring&)>;
using Progress_Callback = std::function<void(unsigned, unsigned)>;

// Operator Approval For Another Lock-Only Retry Group And Notification Before First Write
using Lock_Retry_Callback = std::function<bool(unsigned, const std::wstring&)>;
using Begin_Write_Callback = std::function<void()>;

// Verified USB Storage Interface Path, Serial And Windows Disk Number
struct Device_Target
{
    std::wstring Interface_Path;
    std::wstring Serial_Number;
    std::uint32_t Disk_Number = 0xffffffff;
};

// Local Bytes From A Capture, With Completeness And Capture-Method Metadata
struct IAP_Capture
{
    IAP::Byte_Array Bytes;
    bool Complete = false;
    std::wstring Method;
};

// Collect Present USB Evidence Without Writing Device Data
Guided::USB_Evidence Probe_USB(const Log_Callback& Write_Log);

// Find A Uniquely Identified Compatible IAP Disk
Device_Target Detect_IAP(const Log_Callback& Write_Log, const std::wstring& Expected_Serial = {});

// Read The Validated Virtual Disk And Return Complete Or Partial Output
IAP_Capture Capture_IAP(const Device_Target& Target, const Log_Callback& Write_Log, const Progress_Callback& Progress);

// Acknowledgement Count And Final-Command Uncertainty; Not Proof Of MCU Contents
struct Upload_Result
{
    unsigned Acknowledged_Sectors = 0;
    bool All_Commands_Acknowledged = false, Final_Command_Uncertain = false;
    bool Volume_Lock_Unavailable = false, Write_Attempted = false;
    unsigned Lock_Error = 0, Lock_Attempts = 0;
};

// Send A Prevalidated Physical Transfer Plan After Matching Live Identity And Volume Checks
Upload_Result Upload_IAP(const Device_Target& Target, const IAP::Byte_Array& Snapshot, const IAP::Byte_Array& Firmware,
                         const IAP::Transfer_Simulation& Plan, const Log_Callback& Write_Log,
                         const Progress_Callback& Progress, const Lock_Retry_Callback& Retry_Lock = {},
                         const Begin_Write_Callback& Begin_Write = {});
} // namespace Elite::Device
