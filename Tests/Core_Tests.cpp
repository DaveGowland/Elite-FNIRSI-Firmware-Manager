// Elite FNIRSI Firmware Manager | CoreTests.cpp
// Portable Regression Tests For Identity, FAT Parsing, ZIP Handling And Transfer Planning
// Run Entirely On The PC; Synthetic Firmware And Serials Are Not Hardware Authorizations

#include "../Source/IAP_Image.h"
#include "../Source/Guided_Support.h"
#include <iostream>
#include <stdexcept>
#include <algorithm>

using namespace Elite::IAP;

// Number Of Completed Portable Assertions
unsigned Checks = 0;

// Record A Successful Assertion Or Stop On The First Failed Condition
void Check(bool Value, const char* Label)
{
    ++Checks;
    if (!Value) throw std::runtime_error(Label);
    std::cout << "PASS " << Label << "\n";
}

// Write A Little-Endian 16-Bit Fixture Value
void Write_U16(Byte_Array& Data, size_t Offset, unsigned Value)
{
    Data[Offset] = Value & 255;
    Data[Offset + 1] = (Value >> 8) & 255;
}

// Write A Little-Endian 32-Bit Fixture Value
void Write_U32(Byte_Array& Data, size_t Offset, unsigned Value)
{
    Write_U16(Data, Offset, Value);
    Write_U16(Data, Offset + 2, Value >> 16);
}

// Construct A Synthetic IAP Disk With The Requested FAT Representation
Byte_Array Fixture(bool FAT16_Image)
{
    Byte_Array Data(Disk_Bytes);
    Data[0] = 0xeb;
    Data[1] = 0x3c;
    Data[2] = 0x90;
    Write_U16(Data, 11, 2048);
    Data[13] = 4;
    Write_U16(Data, 14, 6);
    Data[16] = 2;
    Write_U16(Data, 17, 512);
    Write_U16(Data, 19, 4095);
    Data[21] = 0xf8;
    Write_U16(Data, 22, 1);
    const std::string Label = "FAT16   ";
    std::copy(Label.begin(), Label.end(), Data.begin() + 54);
    for (unsigned LBA : {6u, 7u})
    {
        const size_t Base = LBA * Sector_Size;
        Data[Base] = 0xf8;
        Data[Base + 1] = 0xff;
        Data[Base + 2] = 0xff;
        if (FAT16_Image) Data[Base + 3] = 0xff;
    }
    auto Root = Data.begin() + 8 * Sector_Size;
    const std::string Ready = "Ready   TXT";
    std::copy(Ready.begin(), Ready.end(), Root);
    Root[11] = 0x20;
    return Data;
}

// Exercise Portable Core Paths; Optionally Validate A Real Captured Virtual IAP Snapshot
int main(int argc, char** argv)
{
    try
    {
        // Build A Synthetic Application Fixture With Plausible Vectors; No Proprietary Firmware Is Needed
        Byte_Array Firmware(754312, 0);
        Write_U32(Firmware, 0, 0x20036f90);
        Write_U32(Firmware, 4, 0x08008101);
        for (size_t Index = 4096; Index < 8192; Index++)
            Firmware[Index] = uint8_t(Index % 256);
        Check(Inspect_Firmware(Firmware).Valid, "valid vectors");
        auto Damaged_Firmware = Firmware;
        Damaged_Firmware[4] &= 0xfe;
        Check(!Inspect_Firmware(Damaged_Firmware).Valid, "reject non-Thumb reset");
        Check(!Inspect_Firmware(Byte_Array(4)).Valid, "reject short firmware");
        Check(!Inspect_Firmware(Byte_Array(App_Capacity + 4)).Valid, "reject oversized image");

        // Exercise Both FAT Encodings Using Synthetic Virtual Images
        for (bool FAT16_Image : {false, true})
        {
            auto Original = Fixture(FAT16_Image);
            auto Analysis = Analyze(Original);
            Check(Analysis.Valid, "valid virtual disk");
            Check(Analysis.Detected_FAT_Type == (FAT16_Image ? FAT_Type::FAT16 : FAT_Type::FAT12),
                  "identify actual FAT representation");
            Check(Analysis.Geometry.Data_Start_LBA == 16, "data LBA 16");
            Check(Analysis.Geometry.Cluster_Count == 1019, "1019 clusters");
            const auto Result = Simulate(Original, Firmware);
            Check(Result.Verified, "firmware re-extraction exact");
            Check(Result.Clusters == 93, "93 clusters");
            Check(Result.Payload_Sectors == 369, "369 sectors");
            Check(Result.Padding_Bytes == 1400, "1400 pad bytes");
            Check(Result.Proposed_Order.size() == 372, "metadata plus all payload sectors");
            Check(Result.Proposed_Order[3].LBA == 20 && Result.Proposed_Order.back().LBA == 388,
                  "monotonic payload sector order");
            Check(Result.Proposed_Order[4].Payload_Bytes == 2048, "zero-filled sector not skipped");
            Check(Analyze(Original).Entries.size() == 1, "source image unmodified");
            Check(Analyze(Result.Staged_Image).Entries.size() == 2, "staged file exists");
            auto Corrupt = Original;
            Corrupt[7 * Sector_Size + 10] ^= 1;
            Check(!Analyze(Corrupt).Valid, "mismatched FAT copies rejected");
            auto Occupied = Original;
            auto Root = Occupied.begin() + 8 * Sector_Size + 32;
            const std::string Foreign = "EXTRA   TXT";
            std::copy(Foreign.begin(), Foreign.end(), Root);
            Root[11] = 0x20;
            bool Rejected = false;
            try
            {
                Simulate(Occupied, Firmware);
            }
            catch (...)
            {
                Rejected = true;
            }
            Check(Rejected, "unexpected directory entry blocks plan");
        }
        Check(!Analyze(Byte_Array(2048)).Valid, "partial snapshot rejected");
        auto Invalid = Fixture(false);
        Write_U16(Invalid, 11, 512);
        Check(!Analyze(Invalid).Valid, "wrong sector size rejected");
        Check(CRC32(Byte_Array{'1', '2', '3', '4', '5', '6', '7', '8', '9'}) == 0xcbf43926, "ZIP CRC32 known vector");

        // USB Classification And Serial Ownership Tests Use Synthetic Serial Identities
        namespace G = Elite::Guided;
        G::USB_Evidence Evidence;
        Check(G::Classify(Evidence) == G::USB_Mode::Not_Enumerated, "no enumeration never claims measurement mode");
        Evidence.Stock_USB = true;
        Check(G::Classify(Evidence) == G::USB_Mode::Stock_USB, "stock USB alone not IAP");
        Evidence.IAP = true;
        Check(G::Classify(Evidence) == G::USB_Mode::IAP, "known IAP storage evidence");
        Evidence.Sharing = true;
        Check(G::Classify(Evidence) == G::USB_Mode::Conflict, "reject conflicting storage modes");
        Evidence.IAP = false;
        Check(G::Classify(Evidence) == G::USB_Mode::Storage_Sharing, "known SCOPE sharing evidence");
        Evidence.HID_Candidate = true;
        Check(G::Classify(Evidence) == G::USB_Mode::Conflict, "reject simultaneous storage and HID");
        Evidence = {};
        Evidence.HID_Candidate = true;
        Check(G::Classify(Evidence) == G::USB_Mode::HID_Candidate, "candidate not trusted");
        Evidence.HID_Ready = true;
        Check(G::Classify(Evidence) == G::USB_Mode::HID_Ready, "validated HID accepted");
        Evidence.Complete = false;
        Check(G::Classify(Evidence) == G::USB_Mode::Enumeration_Error, "incomplete enumeration not a mode");
        const std::wstring First = L"A0B1C2D3E4F5", Second = L"A1B2C3D4E5F6";
        Check(G::Is_Valid_Serial(First) && G::Is_Valid_Serial(Second),
              "accept observed serial format and another serial");
        Check(!G::Is_Valid_Serial(L"000000000000"), "reject zero serial");
        Check(!G::Is_Valid_Serial(L"../SERIAL123"), "reject invalid path-like serial");
        Check(!G::Is_Valid_Serial(L"A1B2C3D4E5F"), "reject truncated serial");
        Check(G::Serial_From_USB_Instance(L"USB\\VID_2E3C&PID_5720\\A0B1C2D3E4F5", false) == First,
              "parse stock USB root serial using synthetic identity");
        Check(G::Serial_From_USB_Instance(L"USB\\VID_1209&PID_0001\\A1B2C3D4E5F6", true) == Second,
              "parse second HID root serial");
        Check(G::Serial_From_USB_Instance(L"USB\\VID_2E3C&PID_5720&MI_00\\A0B1C2D3E4F5", false).empty(),
              "reject composite child as physical root");
        Check(G::Serial_From_USB_Instance(L"USB\\VID_046D&PID_C548\\A0B1C2D3E4F5", false).empty(),
              "reject unrelated VID/PID");
        Check(G::Serial_From_Storage_Instance(L"USBSTOR\\DISK&VEN_AT32&PROD_MSC_IAP&REV_2.00\\A0B1C2D3E4F5&0", true) ==
                  First,
              "parse genuine IAP storage ID");
        Check(G::Serial_From_Storage_Instance(L"USBSTOR\\DISK&VEN_AT32&PROD_DISK0&REV_2.00\\A1B2C3D4E5F6&0", false) ==
                  Second,
              "parse different meter sharing ID");
        Check(G::Serial_From_Storage_Instance(L"USBSTOR\\DISK&VEN_AT32&PROD_MSC_IAP&REV_3.00\\A0B1C2D3E4F5&0", true)
                  .empty(),
              "reject unexpected bootloader revision");
        Check(G::Serial_From_Storage_Instance(L"USBSTOR\\DISK&VEN_AT32&PROD_MSC_IAP&REV_2.00\\A0B1C2D3E4F5&1", true)
                  .empty(),
              "reject unexpected USB LUN suffix");
        G::USB_Evidence Port;
        Port.IAP = true;
        Port.Stock_USB = true;
        Port.Serials.insert(First);
        Check(G::Unique_Serial(Port) == First && G::Matches_Bound_Serial(Port, First),
              "single same serial accepted for IAP");
        Check(!G::Matches_Bound_Serial(Port, Second), "wrong serial rejected");
        Port.Serials.insert(Second);
        Check(G::Classify(Port) == G::USB_Mode::Multiple_Instruments && !G::Matches_Bound_Serial(Port, First),
              "two attached instruments block operation");
        Port.Serials = {First};
        Port.Identity_Uncertain = true;
        Check(G::Classify(Port) == G::USB_Mode::Identity_Uncertain && G::Unique_Serial(Port).empty(),
              "identity ambiguity cannot bind");
        Port.Identity_Uncertain = false;
        Port.Complete = false;
        Check(!G::Matches_Bound_Serial(Port, First), "incomplete enumeration cannot authorize target");
        Port = {};
        Port.HID_Candidate = true;
        Port.HID_Ready = true;
        Port.Serials = {Second};
        Check(G::Matches_Bound_Serial(Port, Second) && !G::Matches_Bound_Serial(Port, First),
              "post-reboot wrong HID serial cannot be accepted");
        const auto Report_Bytes = [](const std::string& Text) { return Byte_Array(Text.begin(), Text.end()); };
        Check(G::Report_Belongs_To_Serial(Report_Bytes("Firmware SHA256: abc\nTarget serial: A0B1C2D3E4F5\n"), First),
              "legacy upload report belongs to correct instrument");
        Check(!G::Report_Belongs_To_Serial(Report_Bytes("Target serial: A0B1C2D3E4F5\n"), Second),
              "cross-instrument history rejected");
        Check(!G::Report_Belongs_To_Serial(Report_Bytes("Log: Target serial: A0B1C2D3E4F5\n"), First),
              "embedded serial text not accepted as target");
        Check(!G::Report_Belongs_To_Serial(Report_Bytes("Target serial: A0B1C2D3E4F5\nTarget serial: A1B2C3D4E5F6\n"),
                                           First),
              "contradictory serial ownership rejected");

        // Optional Local ZIP Round-Trip And Malformed Archive Tests
        if (argc > 1)
        {
            std::filesystem::path Folder = argv[1];
            std::filesystem::create_directories(Folder);
            auto Data = Folder / "Example.txt";
            const Byte_Array Expected{'E', 'l', 'i', 't', 'e', '\n'};
            Write_Binary(Data, Expected);
            Save_ZIP(Folder / "CoreTest.zip", {Data});
            auto Archive = Read_Binary(Folder / "CoreTest.zip", 1024 * 1024);
            Byte_Array Report;
            Check(G::Read_Stored_Report(Archive, "Example.txt", Report) && Report == Expected,
                  "read prior stored diagnostic ZIP, CRC validated");
            Check(!G::Read_Stored_Report(Archive, "Missing.txt", Report) && Report.empty(), "missing report ignored");
            Check(!G::Read_Stored_Report(Archive, "../Example.txt", Report) && Report.empty(),
                  "unsafe report path rejected");
            auto Damaged = Archive;
            Damaged[30 + std::string("Example.txt").size()] ^= 1;
            Check(!G::Read_Stored_Report(Damaged, "Example.txt", Report) && Report.empty(),
                  "damaged report CRC rejected");
            auto Compressed = Archive;
            Compressed[8] = 8;
            Check(!G::Read_Stored_Report(Compressed, "Example.txt", Report),
                  "unsupported ZIP compression safely rejected");
            Archive.resize(18);
            Check(!G::Read_Stored_Report(Archive, "Example.txt", Report) && Report.empty(), "truncated ZIP rejected");
        }

        // Optional Captured Virtual IAP Image: Test The Canonical Plan Using Synthetic Payload Data
        if (argc > 2)
        {
            const auto Captured = Read_Binary(argv[2], Disk_Bytes);
            const auto Actual = Analyze(Captured);
            Check(Actual.Valid && Actual.Detected_FAT_Type == FAT_Type::FAT16,
                  "real captured IAP FAT16 representation");
            Check(Actual.Entries.size() == 2 && Actual.Entries[0].Name == "Ready.TXT", "real mixed-case Ready marker");
            const auto Plan = Simulate(Captured, Firmware);
            Check(Plan.Verified && Plan.First_Cluster == 3 && Plan.Payload_Sectors == 369,
                  "real captured layout: synthetic 754312-byte image verified");
            Check(Plan.Proposed_Order.size() == 372 && Plan.Proposed_Order.front().LBA == 6 &&
                      Plan.Proposed_Order.back().LBA == 388,
                  "real captured layout: expected proposed sector order");
            Check(Validate_Physical_Plan(Captured, Firmware, Plan),
                  "physical plan gate accepts canonical real FAT16 layout");
            // Model The Archived Factory Dispatcher And Root Entry Parser
            // This Is A Host-Side Regression Check, Not MCU Emulation
            const size_t Root = 8 * Sector_Size + 64;
            Check(Plan.Staged_Image[Root + 11] == 0x20 && Plan.Staged_Image[Root + 43] == 0 &&
                      Plan.Staged_Image[Root + 26] == 3 && Plan.Staged_Image[Root + 27] == 0,
                  "factory root parser can select slot 2");
            Byte_Array Received;
            for (const auto& Item : Plan.Proposed_Order)
            {
                if (Item.LBA < 17) continue;
                const auto Start = Plan.Staged_Image.begin() + size_t(Item.LBA) * Sector_Size;
                Received.insert(Received.end(), Start, Start + Sector_Size);
            }
            Check(Received.size() >= Firmware.size(), "factory dispatch model receives the entire application");
            Received.resize(Firmware.size());
            Check(Received == Firmware, "factory dispatch model preserves first vector sector and exact bytes");
            Check(std::equal(Captured.begin() + 16 * Sector_Size, Captured.begin() + 20 * Sector_Size,
                             Plan.Staged_Image.begin() + 16 * Sector_Size),
                  "first nominal cluster untouched");

            auto Altered = Plan;
            Altered.Proposed_Order[3].LBA = 16;
            Check(!Validate_Physical_Plan(Captured, Firmware, Altered), "reject old ignored LBA 16 upload start");
            Altered = Plan;
            Altered.Proposed_Order[3].LBA = 17;
            Check(!Validate_Physical_Plan(Captured, Firmware, Altered), "reject non-cluster-aligned start");
            Altered = Plan;
            Altered.Staged_Image[Root + 43] = 0x20;
            Check(!Validate_Physical_Plan(Captured, Firmware, Altered),
                  "reject root entry with following nonzero attribute");
            Altered = Plan;
            Altered.Proposed_Order[0].LBA = 0;
            Check(!Validate_Physical_Plan(Captured, Firmware, Altered), "reject boot-sector write");
            Altered = Plan;
            Altered.Proposed_Order.erase(Altered.Proposed_Order.begin() + 4);
            Check(!Validate_Physical_Plan(Captured, Firmware, Altered), "reject omitted all-zero payload sector");
            Altered = Plan;
            std::swap(Altered.Proposed_Order[3], Altered.Proposed_Order[4]);
            Check(!Validate_Physical_Plan(Captured, Firmware, Altered), "reject out-of-order payload");
            Altered = Plan;
            Altered.Staged_Image[20 * Sector_Size + 3] ^= 1;
            Check(!Validate_Physical_Plan(Captured, Firmware, Altered), "reject changed payload bytes");
            Altered = Plan;
            Altered.Staged_Image[0] ^= 1;
            Check(!Validate_Physical_Plan(Captured, Firmware, Altered), "reject altered non-target metadata");
            Altered = Plan;
            Altered.Proposed_Order.back().Payload_Bytes = 2048;
            Check(!Validate_Physical_Plan(Captured, Firmware, Altered), "reject final payload byte count");
            Check(!Validate_Physical_Plan(Fixture(false), Firmware, Simulate(Fixture(false), Firmware)),
                  "reject FAT12 layout for physical upload");
            auto Factory = Firmware;
            Factory.resize(751232);
            Check(Validate_Physical_Plan(Captured, Factory, Simulate(Captured, Factory)),
                  "canonical factory-size recovery plan");
        }
        // Verify That The Experimental Scope Candidate Cannot Bypass Its Serial And Preflight Gate
        namespace Guide = Elite::Guided;
        Check(Guide::Scope_Baseline_Matches(Guide::Full_Scope_Serial, Guide::Full_Scope_Calibration_SHA, 248),
              "original scope calibration baseline passes");
        Check(!Guide::Scope_Baseline_Matches(L"C0FFEE123457", Guide::Full_Scope_Calibration_SHA, 248),
              "scope baseline rejects another serial");
        Check(!Guide::Scope_Baseline_Matches(Guide::Full_Scope_Serial, L"wrong-hash", 248),
              "scope baseline rejects changed calibration");
        Check(!Guide::Scope_Baseline_Matches(Guide::Full_Scope_Serial, Guide::Full_Scope_Calibration_SHA, 247),
              "scope baseline rejects invalid populated byte count");
        Check(Guide::Scope_Upgrade_Allowed(Guide::Full_Scope_Serial, Guide::Full_Scope_SHA, true),
              "exact scope candidate after preflight passes");
        Check(!Guide::Scope_Upgrade_Allowed(Guide::Full_Scope_Serial, Guide::Full_Scope_SHA, false),
              "advanced path cannot authorize scope candidate");
        Check(!Guide::Scope_Upgrade_Allowed(L"C0FFEE123457", Guide::Full_Scope_SHA, true),
              "scope candidate rejects another serial");
        Check(!Guide::Scope_Upgrade_Allowed(Guide::Full_Scope_Serial, L"wrong-hash", true),
              "scope candidate rejects unknown firmware");

        // Exercise The Same Report Format Written By V1.0.0.9 Before A Timed-Out Mode Change
        const std::string Qualified_Report =
            "Target serial: C0FFEE123456\n"
            "Readback expected SHA256: 2eeb97bc6c1d16a17dfecfe884197411678a1da705aee88394370e38b050936b\n"
            "Verification method: known SHA-256 and byte-for-byte local BIN comparison\n"
            "Original same-unit scope qualification calibration baseline: MATCH\n"
            "Calibration read twice and saved file readback: MATCH; bytes: 4096\n"
            "Whole 4 KB SHA256: 0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef\n"
            "Calibration table SHA256: 0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef\n"
            "Table non-FF bytes: 248 / 248\n"
            "Private local backup: Calibration_C0FFEE123456_2026-12-17_16-42-03-051.bin\n"
            "Calibration baseline required: YES\n"
            "Recognized application: Minimal Link\n"
            "Actual application SHA256: 2eeb97bc6c1d16a17dfecfe884197411678a1da705aee88394370e38b050936b\n"
            "Known SHA-256 comparison: MATCH\n"
            "Application byte-for-byte comparison: MATCH\n"
            "Firmware verification: MATCH\n";

        Guide::Scope_Preflight Parsed;
        const auto Parse = [&](const std::string& Value)
        { return Guide::Parse_Scope_Preflight(Byte_Array(Value.begin(), Value.end()), Parsed); };

        Check(Parse(Qualified_Report) && Parsed.Backup_Name == "Calibration_C0FFEE123456_2026-12-17_16-42-03-051.bin",
              "resume accepts matching completed V1.0.0.9 report");
        Check(!Parse(Qualified_Report + "Firmware verification: MATCH\n"),
              "resume rejects duplicate verification fields");
        auto Altered_Report = Qualified_Report;
        Altered_Report.replace(Altered_Report.find("Target serial: C0FFEE123456"), 27, "Target serial: C0FFEE123457");
        Check(!Parse(Altered_Report), "resume rejects different instrument report");
        Altered_Report = Qualified_Report;
        Altered_Report.replace(Altered_Report.find("Firmware verification: MATCH"), 28, "Firmware verification: FAIL");
        Check(!Parse(Altered_Report), "resume rejects failed actual firmware readback");
        Altered_Report = Qualified_Report;
        Altered_Report.replace(Altered_Report.find("Calibration_C0FFEE123456_"), 1, "/");
        Check(!Parse(Altered_Report), "resume rejects unsafe backup filename");
        Check(Guide::Scope_Resume_Result(
                  "SCOPE UPGRADE STOPPED - IAP not detected or wait cancelled. Nothing written.\n"),
              "resume accepts previous mode detection timeout with no write");
        Check(Guide::Scope_Resume_Result("SCOPE PREFLIGHT COMPLETE - Nothing written. Resume with ENABLE LIVE SCOPE in "
                                         "Firmware Upgrade mode.\n"),
              "resume accepts explicitly paused preflight");
        Check(!Guide::Scope_Resume_Result("SCOPE UPGRADE NOT VERIFIED - Programming completion not established.\n"),
              "resume rejects uncertain programming");
        Check(!Guide::Scope_Resume_Result("FULL SCOPE VERIFIED\n"), "resume rejects already upgraded instrument");

        // Retry Only Transient Lock Acquisition Errors And Never A Write
        Check(Guide::Can_Retry_IAP_Lock(5, 1, false), "access denied before write permits lock-only retry");
        Check(Guide::Can_Retry_IAP_Lock(32, 4, false), "sharing violation permits lock-only retry");
        Check(Guide::Can_Retry_IAP_Lock(33, 9, false), "lock violation permits lock-only retry");
        Check(Guide::Can_Retry_IAP_Lock(170, 14, false), "resource busy permits last lock-only retry");
        Check(!Guide::Can_Retry_IAP_Lock(5, Guide::Maximum_IAP_Lock_Attempts, false), "lock attempts bounded");
        Check(!Guide::Can_Retry_IAP_Lock(5, 1, true), "no retry after any write attempt");
        Check(!Guide::Can_Retry_IAP_Lock(2, 1, false), "device/path missing is not retryable");
        Check(!Guide::Can_Retry_IAP_Lock(87, 1, false), "invalid parameter is not retryable");

        std::cout << Checks << " checks passed\n";
        return 0;
    }
    catch (const std::exception& Exception)
    {
        std::cerr << "FAIL: " << Exception.what() << "\n";
        return 1;
    }
}
