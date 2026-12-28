# Third-party notices

EVOLUTION-593 uses the components below. They belong to their authors and keep their own licences; the GPL-3.0 of this
repository does not replace them. Every copyright notice inside those files is kept as it came. This list is based on
the ones made by OptiScaler and ILION. It is not legal advice.

## 1. Git submodules (not stored in this repository)

A submodule is a reference to another repository at a fixed commit. Their files, including the pre-built DLLs some
of them carry (AMD FidelityFX, Intel XeSS, NVAPI), are downloaded from their owners when cloning with
`--recurse-submodules`; this repository does not contain or redistribute them.

| Path | Repository | Pinned commit | Licence, as stated in that repository |
|---|---|---|---|
| `external/FidelityFX-SDK` | GPUOpen-LibrariesAndSDKs/FidelityFX-SDK | `c6efa6bf` (v1.1.4) | MIT (AMD), `LICENSE.txt` |
| `external/FidelityFX-SDK-v2` | GPUOpen-LibrariesAndSDKs/FidelityFX-SDK | `7539ae8b` (v2.4.0) | AMD licence in `docs/license.md`: redistribution in binary form only, no reverse engineering. The code under `Kits/OpenSource` is MIT. |
| `external/xess` | intel/xess | `8fe81bdb` (v3.0.2) | Intel Simplified Software License (October 2022), `LICENSE.txt` |
| `external/nvapi` | NVIDIA/nvapi | `9b181ea5` | MIT (NVIDIA), `License.txt` |
| `external/vulkan` | KhronosGroup/Vulkan-Headers | `8864cdc8` | Apache-2.0 / MIT, see `LICENSE.md` |
| `external/spdlog` | gabime/spdlog | `faa0a7a9` | MIT |
| `external/simpleini` | brofield/simpleini | `6048871e` | MIT |
| `external/magic_enum` | Neargye/magic_enum | `a733a2ea` | MIT |
| `external/unordered_dense` | martinus/unordered_dense | `73f3cbb2` | MIT |

## 2. Source code stored in this repository

| Path | What it is | Licence, from the file headers |
|---|---|---|
| `OptiScaler/include/imgui` | Dear ImGui, with changes by OptiScaler | MIT, `LICENSE.txt` in the folder |
| `OptiScaler/include/fsr2`, `fsr2_212`, `fsr3`, `fsr31` | AMD FidelityFX FSR headers | MIT (AMD) |
| `OptiScaler/include/device_info` | GPUOpen-Tools device_info | MIT (AMD) |
| `OptiScaler/include/detours` | Microsoft Detours headers | MIT (Microsoft), `LICENSE.md` in the folder |
| `OptiScaler/include/sl.param`, `external/streamline`, `external/streamline1` | NVIDIA Streamline headers (2.11.1 in `external/streamline`) | MIT (NVIDIA); notice in the files, and `external/streamline/license.txt`, the licence file of Streamline 2.11.1. The files that licence puts under other terms (`sl_nvperf`) are not here. |
| `external/AntiLag2-SDK` | AMD Anti-Lag 2 SDK | MIT (AMD) |
| `external/latencyflex` | LatencyFleX header | Apache-2.0 (Tatsuyuki Ishi), `LICENSE` in the folder |
| `external/nlohmann` | JSON for Modern C++ | MIT (Niels Lohmann) |
| `external/freetype` | FreeType 2.13.3 headers | FreeType Licence (FTL) or GPLv2, at the choice of the user; `LICENSE.TXT`, `docs/FTL.TXT` and `docs/GPLv2.TXT` in the folder |
| `OptiScaler/menu/font` | Hack typeface by Source Foundry, <https://github.com/source-foundry/Hack>, as a font file and as data in two headers | MIT for the work of the Hack project and Bitstream Vera Licence for Bitstream Vera Sans Mono, on which it is based; `LICENSE.md` in the folder |
| `OptiScaler/menu/font` (added by ILION) | Russo One by Jovanny Lemonad and Share Tech Mono by Carrois Type Design, from Google Fonts <https://github.com/google/fonts>, as data in `RussoOne_Compressed.h` and `ShareTechMono_Compressed.h`, embedded unchanged | SIL Open Font License 1.1, Reserved Font Names "Russo" and "Share"; `OFL-RussoOne.txt` and `OFL-ShareTechMono.txt` in the folder |
| `OptiScaler/include/flag-set-cpp` | flag-set-cpp by Mart Somermaa, <https://github.com/mrts/flag-set-cpp> | MIT, `LICENCE` in the folder |
| `OptiScaler/include/sha1` | SHA-1 by Steve Reid and others | Public domain, as the file states |
| `OptiScaler/include/spdlog_sink` | Log sink by OptiScaler, adapted from spdlog | MIT (Gabi Melman); the `LICENSE` of spdlog is in the folder |
| `OptiScaler/include/d3dx/d3dx12.h` | D3D12 helper structures | MIT, notice in the file |
| `external/reshade/include` | Add-on API headers of ReShade 6.8.0, <https://github.com/crosire/reshade> | BSD 3-Clause, `external/reshade/LICENSE.md` |
| `OptiScaler/menu/font` (EVOLUTION-593) | Permanent Marker by Font Diner, <https://github.com/google/fonts/tree/main/apache/permanentmarker>, embedded in the DLL | Apache License 2.0, `Apache-PermanentMarker.txt` in the folder |
| `OptiScaler/misc/renegado/stb_image.h` | stb_image by Sean Barrett | MIT or public domain, at the end of the file |
| `plugin_sdk` | Plugin SDK of OptiScaler | MIT, `LICENSE` in the folder |
| `external/MFG-Unlocker/RTX40MFG-UI.ini` | Settings for MFG Unlocker | MIT (Michael Robles), `LICENSE.txt` in the folder |
| `OptiScaler/inputs/NVNGX_Compat.h`, `NVNGX_Compat_Vk.h` | What OptiScaler needs on top of the official NVIDIA headers; written for this repository | GPL-3.0, as the rest |

## 3. Pre-built binaries stored in this repository (27 files)

All 27 were put there by OptiScaler. None is an upscaler DLL.

| Files | What they are | Needed to build | Licence and status |
|---|---|---|---|
| `OptiScaler/library/fsr2/*.lib` (8) | AMD FSR 2 static libraries | Yes | Built from AMD's MIT-licensed FSR 2 source. Identified. |
| `OptiScaler/library/fsr2_212/*.lib` (6) | AMD FSR 2.1.2 static libraries | Yes | As above. Identified. |
| `OptiScaler/library/fsr31/*.lib` (10) | AMD FidelityFX SDK 1.1 static libraries | Yes | Built from AMD's MIT-licensed SDK. Identified. |
| `OptiScaler/library/detours/detours.lib` | Microsoft Detours static library | Yes | MIT; the licence text is in `OptiScaler/include/detours/LICENSE.md`. Identified. |
| `OptiScaler/library/vulkan/vulkan-1.lib` | Import library of the Vulkan loader | Yes | Apache-2.0; the licence file of the Vulkan loader is next to it, `LICENSE.txt`. Identified. |
| `external/freetype/freetype.lib` | FreeType static library | Yes | FTL or GPLv2, texts in `external/freetype`. Identified; the FTL asks for a credit, which is given here: portions of this software are copyright of The FreeType Project (www.freetype.org). |

## 4. Files that are not in this repository

| What | Why | Where to get it |
|---|---|---|
| Headers of the NVIDIA DLSS SDK, tag `v310.1.0` | Needed to build; proprietary (NVIDIA RTX SDKs License) | <https://github.com/NVIDIA/DLSS>, folder `include`, to `external/nvidia_dlss_sdk/include` |
| Any DLSS or NVIDIA DLL | NVIDIA's | They come with the games and with NVIDIA's driver |
| MFG Unlocker 1.8.1 (dashdogy, MIT) | It carries programs derived from Intel's XeSS SDK, under Intel's terms | <https://github.com/dashdogy/MFG-Unlocker>. The installer downloads it from there, with the user's consent, only for games without an upscaler |
| `D3D12Core.dll` (optional, `FsrAgilitySDKUpgrade`) | Microsoft's | NuGet package `Microsoft.Direct3D.D3D12` |
| `fxc.exe`, `dxc.exe`, `dxcompiler.dll`, `dxil.dll` | Only to regenerate the precompiled shaders | Windows SDK |

Open point: the NVIDIA RTX SDKs License says the SDK may not be used in a way that makes it subject to an open source
licence. Whether building a GPL-3.0 program against headers each user obtains from NVIDIA is within those terms is a
legal question this repository does not settle. OptiScaler and ILION are in the same position.

## 5. The downloadable package

Next to EVOLUTION-593's own DLL and installer it carries, unmodified and signed by their owners:

- The AMD FidelityFX libraries (`amd_fidelityfx_*.dll`), from section 1. Licence: `FidelityFX_v2_LICENSE.md`.
- The Intel XeSS libraries (`libxess*.dll`, `libxell.dll`), from section 1. Licence: `XeSS_LICENSE.txt`.

The licence texts of everything compiled into the DLL are in `LICENCIAS_DE_TERCEROS.txt`. The package for Radeon also
carries **DLSSNR-AMD** (mochizuki0323, MIT, <https://gitlab.com/mochizuki0323/DLSSNR-AMD>), unmodified and without any
of NVIDIA's data; its licences are in `NR-AMD/Licencias`.
