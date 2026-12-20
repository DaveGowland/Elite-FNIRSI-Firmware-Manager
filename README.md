# Elite FNIRSI Firmware Manager

A Windows program that checks, backs up and updates the firmware of the FNIRSI 2C53T oscilloscope and multimeter over USB.

Author: David Gowland, Elite Automation Limited

> **Experimental. Use At Your Own Risk.** Writing firmware can leave a meter permanently unusable. Everything here was tried on **one** meter. This project is not affiliated with, or supported by, FNIRSI.

![Main Window](Documents/Main_Window.png)

## What It Does

- Finds the meter and shows which USB mode it is in.
- **Check / Back Up:** reads the installed firmware back over USB, compares it byte for byte with the known file, and saves the calibration of that meter. It only reads.
- **Commission New 2C53T:** writes the USB link firmware to a meter with factory V1.2.0, with a check before every step. The link sends readings to a PC.
- Saves a diagnostic ZIP without firmware or raw calibration. It does contain the serial number of the meter, so look inside before you share it.

| USB Mode | USB ID | Used For |
|---|---|---|
| Firmware Upgrade (IAP Mass Storage) | `2E3C:5720` | Writing firmware through the factory bootloader |
| USB Link (HID) | `1209:0001` | Reading firmware and calibration back. Needs the USB link firmware |

## Safety Rules Built Into The Program

- **Exact Files Only.** The SHA-256 of a firmware file must match a known file. Any other file is refused.
- **No Write Retries.** A write command is never repeated. If a write stops or is uncertain, the program says so and stops.
- **Calibration Is Never Written.** Only the application area is sent. Calibration is read twice, and both reads must agree before it is saved.
- **One Meter At A Time.** The same serial number, drive and volume are checked again just before the write.
- **Every Write Step Is Recorded** before it starts, so an interrupted write is reported at the next start.

## Limits

- Only the 2C53T with factory firmware V1.2.0 is supported. Do not try other models or versions.
- Version 1.0.0.16 passed its tests on the PC. The last firmware write to a real meter was made with version 1.0.0.12.
- FNIRSI may change the circuit board without changing the name. The file check cannot see that.
- Calibration belongs to one meter. Never use a calibration file from another meter.
- The live scope upgrade in the source is limited to the one meter it was proven on. It is not active in this version.

## Requirements

- Windows 10 or 11, 64-bit. Developed and tested on Windows 11.
- Administrator permission, because the program reads the upgrade drive of the meter directly.
- To build: Visual Studio 2026 with the Desktop Development With C++ workload (platform toolset v145) and a Windows SDK. No other library is needed.

## Firmware Files You Must Supply

No firmware is included, because it is not ours to share.

| File | SHA-256 | Where To Get It |
|---|---|---|
| `APP_2C53T_V1.2.0_251015.bin` | `a17c5c35c97bb898f15672a1747bc1041d8ed507c16999ddba0d1e4e2ec0c760` | Factory V1.2.0 from FNIRSI |
| `APP_2C53T_V1.2.0_link_caldump.bin` | `2eeb97bc6c1d16a17dfecfe884197411678a1da705aee88394370e38b050936b` | Build it yourself, as below |

The second file is the factory firmware with the USB link added. It was made with `build_link_image.py --without-scope-hook` from fnirsi-2c53t-remote, commit `4d9ac6a9420aa6d9ae12772f501050ac38946cae`, and Arm GNU Toolchain 14.2.rel1. Another commit or compiler can give a different file, which this program refuses.

## Build

1. Open `Elite_FNIRSI_Firmware_Manager.sln` in Visual Studio 2026.
2. Choose `Release` and `x64`.
3. Build the solution. The program is written to `Build\x64\Release`.

Or, in a Developer PowerShell:

```powershell
msbuild Elite_FNIRSI_Firmware_Manager.sln /p:Configuration=Release /p:Platform=x64
```

To build and run the tests, which need no meter:

```powershell
.\Tests\Run_Tests.ps1
```

## Use

1. Disconnect every probe and test lead. Charge the battery. Connect only one meter.
2. Start the program and follow the large panel at the top.
3. For a meter that already has the USB link, press **Check / Back Up**.
4. For a factory V1.2.0 meter, read the Help first, then press **Commission New 2C53T**.
5. During a write, do not unplug the cable, press buttons or turn the meter off.

Press F1 for the full Help, or open `Documents/Elite FNIRSI Firmware Manager Help.html`.

If you want to help, start with **Detect Instrument** and **Capture + Analyze + ZIP**. They only read. Open an issue with the result, and leave the serial number out.

## Disclaimer

Use this program at your own risk. Flashing can brick the meter, and recovery is not guaranteed. A successful firmware check does not prove that the meter measures accurately or safely. Do not rely on a modified meter for mains, industrial or safety-critical work. There is no warranty of any kind.

This is an independent project. It is not affiliated with, endorsed by or supported by FNIRSI. FNIRSI is a name of its owner.

## References And Credits

This program builds on the work of people who studied this meter first. Thank you.

| Project | Used For | License |
|---|---|---|
| [OpenScope-2C53T](https://github.com/DavidClawson/OpenScope-2C53T) | Bootloader, calibration and hardware research | GPL-3.0 |
| [fnirsi-2c53t-remote](https://github.com/john-mayhem/fnirsi-2c53t-remote) | USB link firmware. `HID_Readback.cpp` follows the message handling in its `fnlink.py` | GPL-3.0-or-later |
| [fnirsi-2c53t-link](https://github.com/Metalaria/fnirsi-2c53t-link) | The original USB link that fnirsi-2c53t-remote is based on | GPL-3.0-or-later |
| [FNIRSI Manuals And Firmware](https://www.fnirsi.com/pages/manuals-firmwares) | Factory firmware and manual | Belongs to FNIRSI |

No source files or firmware from these projects are included here.

## License

Copyright (C) 2026 David Gowland, Elite Automation Limited.

Parts follow [fnirsi-2c53t-remote](https://github.com/john-mayhem/fnirsi-2c53t-remote), Copyright (C) 2026 Gonzalo Mejías, GPL-3.0-or-later.

This program is free software under the GNU General Public License, version 3 or, at your option, any later version. See [LICENSE](LICENSE). It comes with no warranty of any kind.
