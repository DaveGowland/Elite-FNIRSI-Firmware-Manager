// Elite FNIRSI Firmware Manager | HID_Readback.h
// Public Contract For The Limited, Read-Only Stock-Link HID Client

#pragma once
#include "IAP_Image.h"
#include "Instrument_Device.h"

namespace Elite::HID
{
// Data Fields Describing A Calibration/Application Readback And Link Version
struct Readback_Result
{
    IAP::Byte_Array Calibration;
    IAP::Byte_Array Application;
    unsigned Protocol = 0, Patch = 0, Mode = 0;
};

// Return A Unique Matching HID Serial, Or An Empty String If Unavailable
std::wstring Probe_Stock_Link(const Device::Log_Callback& Write_Log);

// Read The Supported Application And Calibration; Invoke The Supplied Callbacks With Verified Reads
void Read_Stock_Link(const std::wstring& Expected_Serial, std::size_t Application_Bytes,
                     const Device::Log_Callback& Write_Log, const Device::Progress_Callback& Progress,
                     const std::function<void(const IAP::Byte_Array&)>& Save_Calibration,
                     const std::function<void(const IAP::Byte_Array&)>& Verify_Application);
} // namespace Elite::HID
