// Elite FNIRSI Firmware Manager | IAP_Image.h
// Portable Virtual FAT Image Types And Offline Firmware Planning Interfaces

#pragma once
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace Elite::IAP
{
// Byte Arrays And Exact Supported Instrument Geometry
using Byte_Array = std::vector<std::uint8_t>;
inline constexpr std::uint32_t Sector_Size = 2048;
inline constexpr std::uint32_t Sector_Count = 4095;
inline constexpr std::uint64_t Disk_Bytes = std::uint64_t(Sector_Size) * Sector_Count;

// Factory IAP Write Dispatcher Ignores Byte Offsets Below 0x8800 Except Metadata
// The First Complete Cluster Above That Boundary Is Cluster 3 At LBA 20
inline constexpr std::uint32_t Factory_Minimum_Payload_LBA = 17;
inline constexpr std::uint32_t Factory_First_Payload_Cluster = 3;
inline constexpr std::uint32_t Factory_First_Payload_LBA = 20;
inline constexpr std::uint32_t Factory_Last_Payload_LBA = 388;

// Application Flash Begins After The Stock Bootloader / Settings Region
inline constexpr std::uint32_t App_Base = 0x08007000;
inline constexpr std::uint32_t App_Capacity = 0x08100000 - App_Base;

// Detected Allocation-Table Representation; Ambiguous Layouts Remain Unknown
enum class FAT_Type
{
    Unknown,
    FAT12,
    FAT16
};

// Parsed Root-Directory Entry With File Attributes, First Cluster And Chain
struct Root_Entry
{
    std::string Name;
    std::uint8_t Attributes = 0;
    std::uint32_t First_Cluster = 0, Size = 0, Directory_Offset = 0;
    std::vector<std::uint32_t> Cluster_Chain;
};

// Decoded BIOS Parameter Block And Calculated Filesystem Boundaries
struct Volume_Geometry
{
    std::uint32_t Bytes_Per_Sector = 0, Sectors_Per_Cluster = 0, Reserved_Sectors = 0;
    std::uint32_t FAT_Count = 0, Sectors_Per_FAT = 0, Root_Entries = 0, Total_Sectors = 0;
    std::uint32_t Root_Start_LBA = 0, Root_Sector_Count = 0, Data_Start_LBA = 0, Cluster_Count = 0;
    std::uint8_t Media = 0;
    std::string Declared_Type;
};

// Filesystem Validation Result, Directory Entries, Geometry And Diagnostic Notes
struct Image_Analysis
{
    Volume_Geometry Geometry;
    FAT_Type Detected_FAT_Type = FAT_Type::Unknown;
    bool Valid = false, Copies_Match = false, FAT12_Plausible = false, FAT16_Plausible = false;
    std::uint32_t Free_Clusters = 0;
    std::vector<Root_Entry> Entries;
    std::vector<std::string> Notes;
};

// Application Vector And Size Inspection Result, Not Approval For Physical Upload
struct Firmware_Info
{
    bool Valid = false;
    std::uint32_t Initial_Stack = 0, Reset_Vector = 0;
    std::string Message;
};

// One Sector In The Proposed Transfer, Including Its Role And Payload Byte Count
struct Transfer_Sector
{
    std::uint32_t LBA = 0;
    std::string Kind;
    std::uint32_t Payload_Bytes = 0;
};

// Offline Staged Image, Ordered Transfer Plan And Extraction Verification
struct Transfer_Simulation
{
    Byte_Array Staged_Image;
    std::vector<Transfer_Sector> Proposed_Order;
    std::uint32_t First_Cluster = 0, Clusters = 0, Payload_Sectors = 0, Padding_Bytes = 0;
    bool Verified = false;
};

// Read A Local Binary File Subject To An Explicit Maximum Size
Byte_Array Read_Binary(const std::filesystem::path& Path, std::uint64_t Maximum_Bytes);

// Write An Exact Byte Vector To A Local File
void Write_Binary(const std::filesystem::path& Path, const Byte_Array& Bytes);

// Validate The Virtual IAP Filesystem And Return Parsed Metadata
Image_Analysis Analyze(const Byte_Array& Image);

// Inspect Application Structure; The Caller Still Enforces Known Firmware Hashes
Firmware_Info Inspect_Firmware(const Byte_Array& Firmware);

// Stage A Firmware File In A Copy Of A Snapshot Without Touching The Device
Transfer_Simulation Simulate(const Byte_Array& Snapshot, const Byte_Array& Firmware);

// Check That The Produced Plan Is Canonical And Restricted To Permitted Writes
bool Validate_Physical_Plan(const Byte_Array& Snapshot, const Byte_Array& Firmware, const Transfer_Simulation& Plan);

// Produce A Diagnostic Text Report From Parsed Metadata
std::string Format_Analysis(const Image_Analysis& Analysis);

// Format One Sector Of An Image For The Local Hex Viewer
std::string Format_HEX(const Byte_Array& Image, std::uint32_t LBA);

// Return A Display Label For The Detected Allocation-Table Type
std::string FAT_Name(FAT_Type Type);

// Compute Standard CRC-32 For Stored ZIP Data
std::uint32_t CRC32(const Byte_Array& Bytes);

// Save Only The Supplied Local Files In An Uncompressed ZIP Archive
void Save_ZIP(const std::filesystem::path& ZIP_Path, const std::vector<std::filesystem::path>& Files);
} // namespace Elite::IAP
