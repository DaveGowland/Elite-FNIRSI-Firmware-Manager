// Elite FNIRSI Firmware Manager | IAP_Image.cpp
// Portable IAP Filesystem, Application Inspection, Offline Planning And ZIP Implementation
// This Module Works On PC Memory And Files; It Does Not Open Or Write A Physical Disk

#include "IAP_Image.h"
#include <algorithm>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <limits>
#include <set>
#include <sstream>
#include <stdexcept>

namespace Elite::IAP
{

namespace
{

using std::uint32_t;
using std::uint64_t;

// Read A Little-Endian 16-Bit Value From A Bounds-Checked Byte Array
uint32_t Read_U16(const Byte_Array& Data, size_t Position)
{
    return uint32_t(Data.at(Position)) | (uint32_t(Data.at(Position + 1)) << 8);
}

// Read A Little-Endian 32-Bit Value From The Image
uint32_t Read_U32(const Byte_Array& Data, size_t Position)
{
    return Read_U16(Data, Position) | (Read_U16(Data, Position + 2) << 16);
}

// Store The Lower 16 Bits In Little-Endian Format Within An Image
void Write_U16(Byte_Array& Data, size_t Position, uint32_t Value)
{
    Data.at(Position) = uint8_t(Value);
    Data.at(Position + 1) = uint8_t(Value >> 8);
}

// Store A Little-Endian 32-Bit Value Within An Image
void Write_U32(Byte_Array& Data, size_t Position, uint32_t Value)
{
    Write_U16(Data, Position, Value);
    Write_U16(Data, Position + 2, Value >> 16);
}

// Decode A Packed FAT12 Or FAT16 Allocation-Table Entry
uint32_t FAT_Entry(const Byte_Array& Data, size_t Base, FAT_Type Type, uint32_t Cluster)
{
    if (Type == FAT_Type::FAT16) return Read_U16(Data, Base + 2 * Cluster);
    const uint32_t Value = Read_U16(Data, Base + Cluster + Cluster / 2);
    return Cluster & 1 ? Value >> 4 : Value & 0xfff;
}

// Update One FAT Entry, Preserving The Adjacent Packed FAT12 Nibble
void Set_FAT(Byte_Array& Data, size_t Base, FAT_Type Type, uint32_t Cluster, uint32_t Value)
{
    if (Type == FAT_Type::FAT16)
    {
        Write_U16(Data, Base + 2 * Cluster, Value);
        return;
    }
    const size_t Offset = Base + Cluster + Cluster / 2;
    uint32_t Previous = Read_U16(Data, Offset);
    Write_U16(Data, Offset, Cluster & 1 ? ((Previous & 0xf) | (Value << 4)) : ((Previous & 0xf000) | (Value & 0xfff)));
}

// Return The End-Of-Chain Marker Used When Staging This FAT Type
uint32_t End_Of_Chain(FAT_Type Type)
{
    return Type == FAT_Type::FAT12 ? 0xfff : 0xffff;
}

// Recognize Any Valid End-Of-Chain Marker For The Selected FAT Type
bool Is_End_Of_Chain(FAT_Type Type, uint32_t Value)
{
    return Value >= (Type == FAT_Type::FAT12 ? 0xff8u : 0xfff8u);
}

// Recognize The Bad-Cluster Marker For The Selected FAT Type
bool Is_Bad(FAT_Type Type, uint32_t Value)
{
    return Value == (Type == FAT_Type::FAT12 ? 0xff7u : 0xfff7u);
}

// Render A Bounded Printable ASCII Field And Trim Trailing Padding
std::string Read_Text(const Byte_Array& Data, size_t Position, size_t Length)
{
    std::string Text;
    for (size_t Index = 0; Index < Length; Index++)
    {
        auto Character = Data.at(Position + Index);
        Text += Character >= 32 && Character < 127 ? char(Character) : '.';
    }
    while (!Text.empty() && Text.back() == ' ')
        Text.pop_back();
    return Text;
}

// Calculate The Byte Offset Of One Allocation-Table Copy
size_t FAT_Base(const Volume_Geometry& Volume, uint32_t Copy = 0)
{
    return size_t(Volume.Reserved_Sectors + Copy * Volume.Sectors_Per_FAT) * Volume.Bytes_Per_Sector;
}

// Map A Data Cluster To Its Byte Position Within The Image
size_t Cluster_Offset(const Volume_Geometry& Volume, uint32_t Cluster)
{
    return size_t(Volume.Data_Start_LBA + (Cluster - 2) * Volume.Sectors_Per_Cluster) * Volume.Bytes_Per_Sector;
}

// Follow A FAT Chain With Range, Duplicate And Cycle Checks
std::vector<uint32_t> Read_Cluster_Chain(const Byte_Array& Data, const Volume_Geometry& Volume, FAT_Type Type,
                                         uint32_t First)
{
    std::vector<uint32_t> Chain;
    std::set<uint32_t> Visited;
    for (uint32_t Cluster = First;;)
    {
        if (Cluster < 2 || Cluster > Volume.Cluster_Count + 1 || !Visited.insert(Cluster).second)
            throw std::runtime_error("Invalid or cyclic cluster chain");
        Chain.push_back(Cluster);
        uint32_t Next = FAT_Entry(Data, FAT_Base(Volume), Type, Cluster);
        if (Is_End_Of_Chain(Type, Next)) return Chain;
        Cluster = Next;
    }
}

// Validate Allocation-Table Interpretation Against Geometry And Directory Entries
bool Plausible(const Byte_Array& Data, const Volume_Geometry& Volume, const std::vector<Root_Entry>& Entries,
               FAT_Type Type)
{
    const size_t FAT_Bytes = size_t(Volume.Sectors_Per_FAT) * Volume.Bytes_Per_Sector;
    const uint32_t Maximum_Cluster = Volume.Cluster_Count + 1;
    const size_t Entry_End =
        Type == FAT_Type::FAT12 ? Maximum_Cluster + Maximum_Cluster / 2 + 2 : Maximum_Cluster * 2 + 2;
    if (Entry_End > FAT_Bytes) return false;
    const size_t Base = FAT_Base(Volume);
    if (FAT_Entry(Data, Base, Type, 0) != (Type == FAT_Type::FAT12 ? 0xf00u : 0xff00u) + Volume.Media ||
        !Is_End_Of_Chain(Type, FAT_Entry(Data, Base, Type, 1)))
        return false;
    for (uint32_t Cluster = 2; Cluster <= Maximum_Cluster; Cluster++)
    {
        const uint32_t Value = FAT_Entry(Data, Base, Type, Cluster);
        if (Value != 0 && !Is_End_Of_Chain(Type, Value) && !Is_Bad(Type, Value))
        {
            if (Value < 2 || Value > Maximum_Cluster) return false;
            const uint32_t Next = FAT_Entry(Data, Base, Type, Value);
            if (Next == 0 || Is_Bad(Type, Next)) return false;
        }
    }
    std::set<uint32_t> Assigned;
    try
    {
        for (const Root_Entry& Directory_Item : Entries)
        {
            if (Directory_Item.Attributes & 8) continue;
            if (Directory_Item.First_Cluster == 0)
            {
                if (Directory_Item.Size || (Directory_Item.Attributes & 16)) return false;
                continue;
            }
            const auto Chain = Read_Cluster_Chain(Data, Volume, Type, Directory_Item.First_Cluster);
            if (uint64_t(Chain.size()) * Volume.Bytes_Per_Sector * Volume.Sectors_Per_Cluster < Directory_Item.Size)
                return false;
            for (auto Cluster : Chain)
                if (!Assigned.insert(Cluster).second) return false;
        }
    }
    catch (...)
    {
        return false;
    }
    return true;
}

// Write A Little-Endian 16-Bit Value To The ZIP Stream
void Stream_U16(std::ostream& Stream, uint32_t Value)
{
    Stream.put(char(Value));
    Stream.put(char(Value >> 8));
}

// Write A Little-Endian 32-Bit Value To The ZIP Stream
void Stream_U32(std::ostream& Stream, uint32_t Value)
{
    Stream_U16(Stream, Value);
    Stream_U16(Stream, Value >> 16);
}
} // namespace

// Read A Complete File With An Explicit Upper Size Bound
Byte_Array Read_Binary(const std::filesystem::path& Path, uint64_t Maximum_Bytes)
{
    std::ifstream Stream(Path, std::ios::binary | std::ios::ate);
    if (!Stream) throw std::runtime_error("Cannot open input file");
    const auto End = Stream.tellg();
    if (End < 0 || uint64_t(End) > Maximum_Bytes) throw std::runtime_error("Input file exceeds allowed size");
    Byte_Array Bytes(static_cast<size_t>(End));
    Stream.seekg(0);
    if (!Bytes.empty() &&
        !Stream.read(reinterpret_cast<char*>(Bytes.data()), static_cast<std::streamsize>(Bytes.size())))
        throw std::runtime_error("Incomplete file read");
    return Bytes;
}

// Write Exact Bytes To A Local Output File And Check Stream Completion
void Write_Binary(const std::filesystem::path& Path, const Byte_Array& Bytes)
{
    std::ofstream Stream(Path, std::ios::binary | std::ios::trunc);
    if (!Stream) throw std::runtime_error("Cannot create output file");
    if (!Bytes.empty())
        Stream.write(reinterpret_cast<const char*>(Bytes.data()), static_cast<std::streamsize>(Bytes.size()));
    Stream.close();
    if (!Stream) throw std::runtime_error("Output file write failed");
}

// Return A Human-Readable Allocation-Table Type
std::string FAT_Name(FAT_Type Type)
{
    return Type == FAT_Type::FAT12 ? "FAT12" : Type == FAT_Type::FAT16 ? "FAT16" : "Ambiguous / unknown";
}

// Parse And Validate IAP Volume Geometry, Both FAT Copies And Root Entries
Image_Analysis Analyze(const Byte_Array& Data)
{
    Image_Analysis Analysis;
    auto& Volume = Analysis.Geometry;
    if (Data.size() != Disk_Bytes)
    {
        Analysis.Notes.push_back("Snapshot is not the expected 8,386,560-byte IAP disk.");
        return Analysis;
    }

    // Decode The BIOS Parameter Block Before Computing Any Disk Offsets
    Volume.Bytes_Per_Sector = Read_U16(Data, 11);
    Volume.Sectors_Per_Cluster = Data[13];
    Volume.Reserved_Sectors = Read_U16(Data, 14);
    Volume.FAT_Count = Data[16];
    Volume.Root_Entries = Read_U16(Data, 17);
    Volume.Total_Sectors = Read_U16(Data, 19);
    if (!Volume.Total_Sectors) Volume.Total_Sectors = Read_U32(Data, 32);
    Volume.Media = Data[21];
    Volume.Sectors_Per_FAT = Read_U16(Data, 22);
    Volume.Declared_Type = Read_Text(Data, 54, 8);
    if (Volume.Bytes_Per_Sector != Sector_Size || Volume.Total_Sectors != Sector_Count || !Volume.Sectors_Per_Cluster ||
        (Volume.Sectors_Per_Cluster & (Volume.Sectors_Per_Cluster - 1)) || !Volume.Reserved_Sectors ||
        Volume.FAT_Count != 2 || !Volume.Root_Entries || !Volume.Sectors_Per_FAT)
    {
        Analysis.Notes.push_back("Unsupported or inconsistent BIOS parameter block; planning disabled.");
        return Analysis;
    }

    // Derive Root And Data Boundaries From The Validated Geometry
    Volume.Root_Start_LBA = Volume.Reserved_Sectors + Volume.FAT_Count * Volume.Sectors_Per_FAT;
    Volume.Root_Sector_Count = (Volume.Root_Entries * 32 + Volume.Bytes_Per_Sector - 1) / Volume.Bytes_Per_Sector;
    Volume.Data_Start_LBA = Volume.Root_Start_LBA + Volume.Root_Sector_Count;
    if (Volume.Data_Start_LBA >= Volume.Total_Sectors)
    {
        Analysis.Notes.push_back("Metadata extends beyond disk.");
        return Analysis;
    }
    Volume.Cluster_Count = (Volume.Total_Sectors - Volume.Data_Start_LBA) / Volume.Sectors_Per_Cluster;
    if (Volume.Cluster_Count == 0 || Volume.Cluster_Count >= 65525)
    {
        Analysis.Notes.push_back("Unsupported cluster count.");
        return Analysis;
    }
    const size_t First = FAT_Base(Volume), Second = FAT_Base(Volume, 1),
                 FAT_Bytes = size_t(Volume.Sectors_Per_FAT) * Volume.Bytes_Per_Sector;

    // Both Allocation-Table Copies Must Agree
    Analysis.Copies_Match = std::equal(Data.begin() + First, Data.begin() + First + FAT_Bytes, Data.begin() + Second);
    if (!Analysis.Copies_Match) Analysis.Notes.push_back("FAT copies differ. Physical state must be investigated.");
    for (uint32_t Index = 0; Index < Volume.Root_Entries; Index++)
    {
        size_t Position = size_t(Volume.Root_Start_LBA) * Volume.Bytes_Per_Sector + 32 * Index;
        if (Data[Position] == 0) break;
        if (Data[Position] == 0xe5 || Data[Position + 11] == 0x0f) continue;
        Root_Entry Entry;
        Entry.Attributes = Data[Position + 11];
        Entry.Name = Read_Text(Data, Position, 8);
        const auto Extension = Read_Text(Data, Position + 8, 3);
        if (!Extension.empty() && !(Entry.Attributes & 8)) Entry.Name += "." + Extension;
        Entry.First_Cluster = Read_U16(Data, Position + 26);
        Entry.Size = Read_U32(Data, Position + 28);
        Entry.Directory_Offset = uint32_t(Position);
        Analysis.Entries.push_back(Entry);
    }
    Analysis.FAT12_Plausible =
        Volume.Cluster_Count < 4085 && Plausible(Data, Volume, Analysis.Entries, FAT_Type::FAT12);
    Analysis.FAT16_Plausible = Plausible(Data, Volume, Analysis.Entries, FAT_Type::FAT16);
    // A FAT16-Text Label Does Not Override The Actual FAT Bytes - If Both
    // Interpretations Are Plausible, Refuse To Guess For This Virtual Disk
    if (Analysis.FAT12_Plausible && !Analysis.FAT16_Plausible)
        Analysis.Detected_FAT_Type = FAT_Type::FAT12;
    else if (Analysis.FAT16_Plausible && !Analysis.FAT12_Plausible)
        Analysis.Detected_FAT_Type = FAT_Type::FAT16;
    else
        Analysis.Notes.push_back("FAT interpretation ambiguous or invalid. No staged image can be produced.");
    if (Volume.Cluster_Count < 4085 && Volume.Declared_Type == "FAT16")
        Analysis.Notes.push_back("FAT16 text conflicts with standard FAT12 cluster-count classification.");
    if (Analysis.Detected_FAT_Type != FAT_Type::Unknown)
    {
        for (uint32_t Cluster = 2; Cluster <= Volume.Cluster_Count + 1; Cluster++)
            if (FAT_Entry(Data, First, Analysis.Detected_FAT_Type, Cluster) == 0) Analysis.Free_Clusters++;
    }
    Analysis.Valid = Analysis.Copies_Match && Analysis.Detected_FAT_Type != FAT_Type::Unknown;
    if (Analysis.Valid)
    {
        for (auto& Entry : Analysis.Entries)
        {
            if (!(Entry.Attributes & 8) && Entry.First_Cluster >= 2)
                Entry.Cluster_Chain = Read_Cluster_Chain(Data, Volume, Analysis.Detected_FAT_Type, Entry.First_Cluster);
        }
    }
    return Analysis;
}

// Check Size And Cortex-M Initial Stack/Reset Vector Plausibility; No Upload Authorization
Firmware_Info Inspect_Firmware(const Byte_Array& Data)
{
    Firmware_Info Result;
    if (Data.size() < 8 || Data.size() > App_Capacity || Data.size() % 4)
    {
        Result.Message = "Invalid application size or alignment.";
        return Result;
    }

    // The Initial Stack Pointer And Thumb Reset Vector Are Necessary Structure Checks
    Result.Initial_Stack = Read_U32(Data, 0);
    Result.Reset_Vector = Read_U32(Data, 4);
    if (Result.Initial_Stack < 0x20000000 || Result.Initial_Stack > 0x20038000 || Result.Initial_Stack % 4 ||
        !(Result.Reset_Vector & 1) || (Result.Reset_Vector & ~1u) < App_Base ||
        uint64_t(Result.Reset_Vector & ~1u) >= uint64_t(App_Base) + Data.size())
    {
        Result.Message = "Vector table is inconsistent with the 2C53T application address and RAM.";
        return Result;
    }
    Result.Valid = true;
    Result.Message = "Plausible Cortex-M application vector table; not a compatibility or authenticity guarantee.";
    return Result;
}

// Stage The Selected Firmware Entirely Offline And Verify Its Extracted Bytes
Transfer_Simulation Simulate(const Byte_Array& Snapshot, const Byte_Array& Firmware)
{
    const auto Analysis = Analyze(Snapshot);
    const auto& Volume = Analysis.Geometry;
    if (!Analysis.Valid) throw std::runtime_error("FAT analysis is not conclusive; simulation stopped.");
    if (!Inspect_Firmware(Firmware).Valid) throw std::runtime_error("Firmware vector table failed validation.");
    bool Ready = false;
    for (const auto& Directory_Item : Analysis.Entries)
    {
        if (Directory_Item.Attributes & 8) continue;
        std::string Upper_Name = Directory_Item.Name;
        for (char& Character : Upper_Name)
            if (Character >= 'a' && Character <= 'z') Character = char(Character - 'a' + 'A');
        if (Upper_Name == "READY.TXT" && Directory_Item.Size == 0 && Directory_Item.First_Cluster == 0)
        {
            Ready = true;
            continue;
        }
        throw std::runtime_error(
            "Unexpected existing file/directory; use a clean READY.TXT IAP snapshot. No changes made.");
    }
    if (!Ready) throw std::runtime_error("READY.TXT missing; simulation stopped.");
    if (Analysis.Free_Clusters != Volume.Cluster_Count)
        throw std::runtime_error(
            "IAP allocation table is not empty; refusing a staged transfer for a non-clean virtual disk.");

    // Stage Changes In A Separate Byte Vector; Keep The Captured Image Untouched
    Transfer_Simulation Plan;
    Plan.Staged_Image = Snapshot;
    const uint32_t Cluster_Bytes = Volume.Bytes_Per_Sector * Volume.Sectors_Per_Cluster;
    Plan.Clusters = uint32_t((Firmware.size() + Cluster_Bytes - 1) / Cluster_Bytes);
    Plan.Payload_Sectors = uint32_t((Firmware.size() + Volume.Bytes_Per_Sector - 1) / Volume.Bytes_Per_Sector);
    Plan.Padding_Bytes = Plan.Payload_Sectors * Volume.Bytes_Per_Sector - uint32_t(Firmware.size());
    uint32_t Free_Run = 0;
    // Do Not Place Firmware In The First Nominal Data Sector
    // The Archived Factory Dispatcher At 0x080020B0 Discards LBA 16
    // Skip The Entire Cluster Rather Than Start A File Mid-Cluster
    for (uint32_t Cluster = 2; Cluster <= Volume.Cluster_Count + 1; Cluster++)
    {
        const auto Cluster_LBA = Volume.Data_Start_LBA + (Cluster - 2) * Volume.Sectors_Per_Cluster;
        if (Cluster_LBA < Factory_Minimum_Payload_LBA) continue;

        Free_Run = FAT_Entry(Snapshot, FAT_Base(Volume), Analysis.Detected_FAT_Type, Cluster) == 0 ? Free_Run + 1 : 0;
        if (Free_Run == Plan.Clusters)
        {
            Plan.First_Cluster = Cluster - Free_Run + 1;
            break;
        }
    }
    if (!Plan.First_Cluster) throw std::runtime_error("No contiguous free cluster run.");
    // Arrival Order Is Critical On This Virtual Bootloader: The Offline Plan
    // Includes Every Payload Sector, Even If Its Bytes Match The Source Disk
    // No Transport Is Implemented Here
    for (uint32_t Copy = 0; Copy < Volume.FAT_Count; Copy++)
    {
        for (uint32_t Index = 0; Index < Plan.Clusters; Index++)
        {
            const uint32_t Cluster = Plan.First_Cluster + Index;
            Set_FAT(Plan.Staged_Image, FAT_Base(Volume, Copy), Analysis.Detected_FAT_Type, Cluster,
                    Index + 1 == Plan.Clusters ? End_Of_Chain(Analysis.Detected_FAT_Type) : Cluster + 1);
        }
    }

    // Find A Free Directory Slot Without Replacing READY.TXT Or Another Entry
    size_t Slot = 0;
    for (uint32_t Index = 0; Index < Volume.Root_Entries; Index++)
    {
        const size_t Position = size_t(Volume.Root_Start_LBA) * Volume.Bytes_Per_Sector + 32 * Index;
        if (Snapshot[Position] == 0 || Snapshot[Position] == 0xe5)
        {
            Slot = Position;
            break;
        }
    }
    if (!Slot) throw std::runtime_error("No free root directory entry.");
    std::fill_n(Plan.Staged_Image.begin() + Slot, 32, std::uint8_t{0});
    const std::string Name = "APP_CAL BIN";
    std::copy(Name.begin(), Name.end(), Plan.Staged_Image.begin() + Slot);
    Plan.Staged_Image[Slot + 11] = 0x20;
    Write_U16(Plan.Staged_Image, Slot + 26, Plan.First_Cluster);
    Write_U32(Plan.Staged_Image, Slot + 28, uint32_t(Firmware.size()));
    const size_t Destination = Cluster_Offset(Volume, Plan.First_Cluster);
    std::fill_n(Plan.Staged_Image.begin() + Destination, size_t(Plan.Clusters) * Cluster_Bytes, std::uint8_t{0});
    std::copy(Firmware.begin(), Firmware.end(), Plan.Staged_Image.begin() + Destination);
    for (uint32_t LBA = Volume.Reserved_Sectors; LBA < Volume.Data_Start_LBA; LBA++)
    {
        const size_t Position = size_t(LBA) * Volume.Bytes_Per_Sector;
        if (!std::equal(Snapshot.begin() + Position, Snapshot.begin() + Position + Volume.Bytes_Per_Sector,
                        Plan.Staged_Image.begin() + Position))
            Plan.Proposed_Order.push_back({LBA, "Metadata", 0});
    }
    const uint32_t Data_LBA = uint32_t(Destination / Volume.Bytes_Per_Sector);
    for (uint32_t Index = 0; Index < Plan.Payload_Sectors; Index++)
    {
        const uint32_t Remaining = uint32_t(Firmware.size()) - Index * Volume.Bytes_Per_Sector;
        Plan.Proposed_Order.push_back({Data_LBA + Index, "Payload", std::min(Remaining, Volume.Bytes_Per_Sector)});
    }

    // Independently Re-Extract Staged Data And Compare The Firmware Bytes
    const auto Check = Analyze(Plan.Staged_Image);
    const auto Chain = Read_Cluster_Chain(Plan.Staged_Image, Volume, Analysis.Detected_FAT_Type, Plan.First_Cluster);
    Byte_Array Extracted;
    for (uint32_t Cluster : Chain)
    {
        const size_t Position = Cluster_Offset(Volume, Cluster);
        Extracted.insert(Extracted.end(), Plan.Staged_Image.begin() + Position,
                         Plan.Staged_Image.begin() + Position + Cluster_Bytes);
    }
    Extracted.resize(Firmware.size());
    Plan.Verified = Check.Valid && Check.Detected_FAT_Type == Analysis.Detected_FAT_Type &&
                    Chain.size() == Plan.Clusters && Extracted == Firmware;
    if (!Plan.Verified) throw std::runtime_error("Offline staged-image verification failed.");
    return Plan;
}

// Rebuild The Canonical Plan And Require Exact Correspondence With Permitted Sectors And Bytes
bool Validate_Physical_Plan(const Byte_Array& Snapshot, const Byte_Array& Firmware, const Transfer_Simulation& Plan)
{
    // Fixed Geometry Established By Real Capture - This Gate Is Deliberately
    // Narrower Than The General-Purpose Offline Filesystem Simulator
    if (Snapshot.size() != Disk_Bytes || Plan.Staged_Image.size() != Disk_Bytes || !Plan.Verified ||
        Plan.First_Cluster != Factory_First_Payload_Cluster || (Firmware.size() != 754312 && Firmware.size() != 751232))
        return false;
    const auto Geometry = Analyze(Snapshot);
    if (!Geometry.Valid || Geometry.Detected_FAT_Type != FAT_Type::FAT16 || Geometry.Free_Clusters != 1019 ||
        Geometry.Geometry.Data_Start_LBA != 16 || Geometry.Geometry.Root_Start_LBA != 8 ||
        Geometry.Geometry.Sectors_Per_Cluster != 4 || Geometry.Geometry.Reserved_Sectors != 6 ||
        Geometry.Geometry.Sectors_Per_FAT != 1)
        return false;

    // Limit The Physical Plan To The Exact Canonical Payload And Metadata Sequence
    const uint32_t Sectors = uint32_t((Firmware.size() + Sector_Size - 1) / Sector_Size);
    if (Plan.Payload_Sectors != Sectors || Plan.Proposed_Order.size() != size_t(3 + Sectors)) return false;
    for (uint32_t Index = 0; Index < 3; Index++)
    {
        const auto& Entry = Plan.Proposed_Order[Index];
        if (Entry.LBA != 6 + Index || Entry.Kind != "Metadata" || Entry.Payload_Bytes != 0) return false;
    }
    for (uint32_t Index = 0; Index < Sectors; Index++)
    {
        const auto& Entry = Plan.Proposed_Order[3 + Index];
        if (Entry.LBA != Factory_First_Payload_LBA + Index || Entry.Kind != "Payload" ||
            Entry.Payload_Bytes != std::min<uint32_t>(Sector_Size, uint32_t(Firmware.size()) - Index * Sector_Size))
            return false;
    }
    // The Factory Root Parser Starts At Directory Slot 2 And Selects An
    // Archive Entry Only When The Following Entry Attribute Is Zero
    const size_t Directory_Entry = size_t(8) * Sector_Size + 64;
    const auto& Staged = Plan.Staged_Image;
    if (Staged[Directory_Entry + 11] != 0x20 || Staged[Directory_Entry + 43] != 0 ||
        Read_U16(Staged, Directory_Entry + 26) != Factory_First_Payload_Cluster ||
        Read_U32(Staged, Directory_Entry + 28) != Firmware.size() || Staged[Directory_Entry + 8] != 'B' ||
        Staged[Directory_Entry + 9] != 'I' || Staged[Directory_Entry + 10] != 'N')
        return false;

    // Reconstruct A Canonical Staged Copy Independently From The Caller's
    // Proposed Order, Then Require Every Byte And Sector To Match
    try
    {
        const auto Canonical = Simulate(Snapshot, Firmware);
        if (Canonical.Staged_Image != Plan.Staged_Image) return false;
    }
    catch (...)
    {
        return false;
    }
    return std::equal(Firmware.begin(), Firmware.end(),
                      Plan.Staged_Image.begin() + Factory_First_Payload_LBA * Sector_Size);
}

// Serialize The Filesystem And Validation Result Into A Diagnostic Report
std::string Format_Analysis(const Image_Analysis& Analysis)
{
    std::ostringstream Output;
    const auto& Volume = Analysis.Geometry;
    Output << "IAP filesystem analysis\n"
           << "Bytes per sector: " << Volume.Bytes_Per_Sector << "\nSectors per cluster: " << Volume.Sectors_Per_Cluster
           << "\nReserved sectors: " << Volume.Reserved_Sectors << "\nFAT copies: " << Volume.FAT_Count
           << "\nSectors/FAT: " << Volume.Sectors_Per_FAT << "\nRoot entries: " << Volume.Root_Entries
           << "\nTotal sectors: " << Volume.Total_Sectors << "\nRoot LBA: " << Volume.Root_Start_LBA
           << "\nData LBA: " << Volume.Data_Start_LBA << "\nClusters: " << Volume.Cluster_Count
           << "\nBPB type text: " << Volume.Declared_Type
           << "\nFAT copies match: " << (Analysis.Copies_Match ? "YES" : "NO")
           << "\nFAT12 plausible: " << (Analysis.FAT12_Plausible ? "YES" : "NO")
           << "\nFAT16 plausible: " << (Analysis.FAT16_Plausible ? "YES" : "NO")
           << "\nInterpretation: " << FAT_Name(Analysis.Detected_FAT_Type)
           << "\nFree clusters: " << Analysis.Free_Clusters << "\n";
    for (const auto& Directory_Item : Analysis.Entries)
    {
        Output << "Root: " << Directory_Item.Name << "  attr=" << unsigned(Directory_Item.Attributes)
               << "  cluster=" << Directory_Item.First_Cluster << "  size=" << Directory_Item.Size << "\n";
        if (!Directory_Item.Cluster_Chain.empty())
        {
            Output << "  Chain:";
            for (auto Cluster : Directory_Item.Cluster_Chain)
                Output << ' ' << Cluster;
            Output << "\n";
        }
    }
    for (const auto& Note : Analysis.Notes)
        Output << "NOTE: " << Note << "\n";
    return Output.str();
}

// Render One Local Snapshot Sector As Hexadecimal And Printable ASCII
std::string Format_HEX(const Byte_Array& Data, uint32_t LBA)
{
    if (LBA >= Sector_Count || Data.size() != Disk_Bytes)
        throw std::runtime_error("Sector out of range or no complete snapshot.");
    std::ostringstream Output;
    Output << std::hex << std::setfill('0');
    const size_t Base = size_t(LBA) * Sector_Size;
    Output << "LBA " << std::dec << LBA << " (2048 bytes)\n" << std::hex;
    for (size_t Index = 0; Index < Sector_Size; Index += 16)
    {
        Output << std::setw(8) << Base + Index << "  ";
        for (size_t Column = 0; Column < 16; Column++)
            Output << std::setw(2) << unsigned(Data[Base + Index + Column]) << " ";
        Output << " ";
        for (size_t Column = 0; Column < 16; Column++)
        {
            auto Character = Data[Base + Index + Column];
            Output << (Character >= 32 && Character < 127 ? char(Character) : '.');
        }
        Output << "\n";
    }
    return Output.str();
}

// Calculate The Standard ZIP CRC-32 Over A Byte Array
uint32_t CRC32(const Byte_Array& Data)
{
    uint32_t CRC = 0xffffffff;
    for (auto Byte_Value : Data)
    {
        CRC ^= Byte_Value;
        for (unsigned Bit = 0; Bit < 8; Bit++)
            CRC = (CRC >> 1) ^ (0xedb88320u & uint32_t(0 - int(CRC & 1)));
    }
    return ~CRC;
}

// Write A Stored ZIP With Explicit Metadata And CRCs; No Compression Dependency
void Save_ZIP(const std::filesystem::path& Path, const std::vector<std::filesystem::path>& Files)
{
    // Central-Directory Metadata For One Stored Diagnostic Archive Entry
    struct ZIP_Entry
    {
        std::string Name;
        uint32_t CRC, Size, Offset;
    };

    if (Files.empty() || Files.size() > 65535) throw std::runtime_error("Invalid ZIP file list.");
    std::ofstream Output(Path, std::ios::binary | std::ios::trunc);
    if (!Output) throw std::runtime_error("Cannot create ZIP.");
    std::vector<ZIP_Entry> Index;
    std::set<std::string> Names;
    const std::time_t Now = std::time(nullptr);
    std::tm Local{};
#ifdef _WIN32
    localtime_s(&Local, &Now);
#else
    localtime_r(&now, &local);
#endif
    const uint32_t DOS_Date = (uint32_t(std::clamp(Local.tm_year + 1900, 1980, 2107) - 1980) << 9) |
                              (uint32_t(std::clamp(Local.tm_mon + 1, 1, 12)) << 5) |
                              uint32_t(std::clamp(Local.tm_mday, 1, 31));
    const uint32_t DOS_Time =
        (uint32_t(Local.tm_hour) << 11) | (uint32_t(Local.tm_min) << 5) | uint32_t(Local.tm_sec / 2);
    for (const auto& File : Files)
    {
        const auto Data = Read_Binary(File, 64 * 1024 * 1024);
        ZIP_Entry Entry{File.filename().u8string(), CRC32(Data), uint32_t(Data.size()), uint32_t(Output.tellp())};
        if (Entry.Name.size() > 65535 || !Names.insert(Entry.Name).second)
            throw std::runtime_error("Invalid or duplicate ZIP entry.");
        Stream_U32(Output, 0x04034b50);
        Stream_U16(Output, 20);
        Stream_U16(Output, 0x800);
        Stream_U16(Output, 0);
        Stream_U16(Output, DOS_Time);
        Stream_U16(Output, DOS_Date);
        Stream_U32(Output, Entry.CRC);
        Stream_U32(Output, Entry.Size);
        Stream_U32(Output, Entry.Size);
        Stream_U16(Output, uint32_t(Entry.Name.size()));
        Stream_U16(Output, 0);
        Output << Entry.Name;
        Output.write(reinterpret_cast<const char*>(Data.data()), static_cast<std::streamsize>(Data.size()));
        Index.push_back(Entry);
    }
    const uint32_t Central_Start = uint32_t(Output.tellp());
    for (const auto& Entry : Index)
    {
        Stream_U32(Output, 0x02014b50);
        Stream_U16(Output, 20);
        Stream_U16(Output, 20);
        Stream_U16(Output, 0x800);
        Stream_U16(Output, 0);
        Stream_U16(Output, DOS_Time);
        Stream_U16(Output, DOS_Date);
        Stream_U32(Output, Entry.CRC);
        Stream_U32(Output, Entry.Size);
        Stream_U32(Output, Entry.Size);
        Stream_U16(Output, uint32_t(Entry.Name.size()));
        Stream_U16(Output, 0);
        Stream_U16(Output, 0);
        Stream_U16(Output, 0);
        Stream_U16(Output, 0);
        Stream_U32(Output, 0);
        Stream_U32(Output, Entry.Offset);
        Output << Entry.Name;
    }
    const uint32_t Central_Size = uint32_t(Output.tellp()) - Central_Start;
    Stream_U32(Output, 0x06054b50);
    Stream_U16(Output, 0);
    Stream_U16(Output, 0);
    Stream_U16(Output, uint32_t(Index.size()));
    Stream_U16(Output, uint32_t(Index.size()));
    Stream_U32(Output, Central_Size);
    Stream_U32(Output, Central_Start);
    Stream_U16(Output, 0);
    Output.close();
    if (!Output) throw std::runtime_error("ZIP write failed.");
}
} // namespace Elite::IAP
