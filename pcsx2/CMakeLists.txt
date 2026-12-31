# All flags, libraries, etc, that are shared between PCSX2 compilation files
add_library(PCSX2_FLAGS INTERFACE)

if(DISABLE_ADVANCE_SIMD OR LTO_PCSX2_CORE)
	# Fixes issues with some compiler + linker combinations
	add_library(PCSX2 OBJECT)
else()
	add_library(PCSX2)
endif()
target_link_libraries(PCSX2 PRIVATE PCSX2_FLAGS)

target_compile_features(PCSX2_FLAGS INTERFACE cxx_std_17)
target_compile_definitions(PCSX2_FLAGS INTERFACE "${PCSX2_DEFS}")
target_compile_options(PCSX2_FLAGS INTERFACE "${PCSX2_WARNINGS}")

if(ENABLE_QT_UI AND ENABLE_QT_DEBUGGER)
	target_compile_definitions(PCSX2_FLAGS INTERFACE ENABLE_QT_DEBUGGER)
endif()

# Multi-configuration generators share this option across all build types.
set(_pine_debugger_default OFF)
if(NOT CMAKE_CONFIGURATION_TYPES AND CMAKE_BUILD_TYPE MATCHES "^(Debug|Devel)$")
	set(_pine_debugger_default ON)
endif()
option(ENABLE_PINE_DEBUGGER "Compile the PINE debugger, execution probes and evidence recorders. Standard PINE commands are always available." ${_pine_debugger_default})

if(ENABLE_PINE_DEBUGGER)
	target_compile_definitions(PCSX2_FLAGS INTERFACE ENABLE_PINE_DEBUGGER)
	target_compile_definitions(PCSX2 INTERFACE ENABLE_PINE_DEBUGGER)
endif()

if(ENABLE_RECOMPILER_TEST_HOOKS)
	target_compile_definitions(PCSX2_FLAGS INTERFACE PCSX2_RECOMPILER_TESTS)
endif()

# Check that people use the good file
if(NOT TOP_CMAKE_WAS_SOURCED)
	message(FATAL_ERROR "
	You did not 'cmake' the good CMakeLists.txt file. Use the one in the top dir.
	It is advice to delete all wrongly generated cmake stuff => CMakeFiles & CMakeCache.txt")
endif()

if(MSVC)
	if (NOT USE_CLANG_CL AND MSVC_VERSION GREATER_EQUAL 1930)
		target_compile_options(PCSX2_FLAGS INTERFACE /fp:contract)
	endif()
	target_compile_options(PCSX2_FLAGS INTERFACE /GS-)
else()
	target_compile_options(PCSX2_FLAGS INTERFACE
		-ffp-contract=fast
		-fno-strict-aliasing
		-Wstrict-aliasing # Allow to track strict aliasing issue.
		-Wno-parentheses
		-Wno-missing-braces
		-Wno-unknown-pragmas
	)
	# Apple clang 21 (Xcode 27) moves repeated code into shared functions even at -O3, which puts several calls
	# inside every hot interpreter handler.
	if(APPLE AND ARCH_ARM64)
		target_compile_options(PCSX2_FLAGS INTERFACE -mno-outline)
		if(LTO_PCSX2_CORE)
			target_link_options(PCSX2 PUBLIC "SHELL:-Wl,-mllvm,-enable-machine-outliner=never")
		endif()
	endif()
endif()

option(PCSX2_PGO_GENERATE "Instrument PCSX2 core with LLVM IR PGO (-fprofile-generate)" OFF)
set(PCSX2_PGO_PROFILE "" CACHE FILEPATH "Absolute path to merged LLVM .profdata file for PCSX2 core IR PGO (-fprofile-use)")

if(PCSX2_PGO_GENERATE AND PCSX2_PGO_PROFILE)
	message(FATAL_ERROR "PCSX2_PGO_GENERATE and PCSX2_PGO_PROFILE cannot both be set.")
endif()
if(PCSX2_PGO_GENERATE AND ARMSX2_APP_STORE)
	message(FATAL_ERROR "PCSX2_PGO_GENERATE cannot be enabled in App Store builds.")
endif()
if((PCSX2_PGO_GENERATE OR PCSX2_PGO_PROFILE) AND NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
	message(FATAL_ERROR "PCSX2_PGO_GENERATE / PCSX2_PGO_PROFILE require Clang or AppleClang.")
endif()

# File-local functions are keyed by source path. Without the folder, a profile also fits a checkout elsewhere;
# with it, clang drops them all and says nothing. Training and use need the same setting.
set(PCSX2_PGO_NAMES -mllvm -static-func-full-module-prefix=false)
if(PCSX2_PGO_GENERATE)
	target_compile_options(PCSX2_FLAGS INTERFACE -fprofile-generate ${PCSX2_PGO_NAMES})
	target_link_options(PCSX2 PUBLIC -fprofile-generate)
elseif(PCSX2_PGO_PROFILE)
	if(NOT IS_ABSOLUTE "${PCSX2_PGO_PROFILE}" OR NOT EXISTS "${PCSX2_PGO_PROFILE}")
		message(FATAL_ERROR "PCSX2_PGO_PROFILE must name an existing absolute .profdata file: '${PCSX2_PGO_PROFILE}'")
	endif()
	# Indirect-call promotion slows the tapes down, so keep it off.
	# Applied at the end of this file to the emulation sources only: training runs the null renderer, so the
	# profile would mark the GS renderers cold.
	# A source's options take no SHELL: groups, so -mllvm and its argument go in as two entries.
	set(PCSX2_PGO_USE_OPTIONS
		"-fprofile-use=${PCSX2_PGO_PROFILE}"
		-mllvm -disable-icp
		${PCSX2_PGO_NAMES}
		-Wno-profile-instr-out-of-date
		-Wno-profile-instr-unprofiled
	)
	if(APPLE AND ARCH_ARM64 AND LTO_PCSX2_CORE)
		target_link_options(PCSX2 PUBLIC "SHELL:-Wl,-mllvm,-disable-icp")
	endif()
endif()

if(WIN32)
	set(MIN_WIN32 0x0A00)
	target_compile_definitions(PCSX2_FLAGS INTERFACE
		WINVER=${MIN_WIN32}
		_WIN32_WINNT=${MIN_WIN32}
		WIN32_LEAN_AND_MEAN
		WIL_SUPPRESS_EXCEPTIONS
	)
endif(WIN32)

option(BAKE_SHADERS_IN_CPP "Bake shaders into C++ source files" OFF)
if(BAKE_SHADERS_IN_CPP)
	include(ShaderToCpp)
	shader_to_cpp(SHADER_FILES SHADER_FILES_CPP CPP_OUTPUT_DIR)
	add_custom_target(GeneratedShaders DEPENDS ${SHADER_FILES} ${SHADER_FILES_CPP})
	add_dependencies(PCSX2 GeneratedShaders)
	target_compile_definitions(PCSX2_FLAGS INTERFACE BAKE_SHADERS_IN_CPP=1)
	target_include_directories(PCSX2_FLAGS INTERFACE ${CPP_OUTPUT_DIR})
endif()

# Main pcsx2 source
set(pcsx2Sources
	Achievements.cpp
	Arcade/AcGameFile.cpp
	Arcade/ArcadeFiles.cpp
	Arcade/ArcadeInput.cpp
	Arcade/ArcadeSetup.cpp
	AutoTune/AutoTuneApplier.cpp
	AutoTune/AutoTuneController.cpp
	AutoTune/AutoTuneSampler.cpp
	AutoTune/AutoTuneStore.cpp
	Autosave.cpp
	BuildVersion.cpp
	Cache.cpp
	COP0.cpp
	COP2.cpp
	Counters.cpp
	Dmac.cpp
	EECycleRate.cpp
	EECycleRateController.cpp
	EECycleRateSampler.cpp
	GameDatabase.cpp
	Elfheader.cpp
	FW.cpp
	FiFo.cpp
	FPU.cpp
	GSPace.cpp
	GameList.cpp
	Gif.cpp
	Gif_Logger.cpp
	Gif_Unit.cpp
	GS.cpp
	GSDumpReplayer.cpp
	Host.cpp
	Hotkeys.cpp
	Hw.cpp
	HwRead.cpp
	HwWrite.cpp
	LayeredSettingsInterface.cpp
	INISettingsInterface.cpp
	Interpreter.cpp
	IopBios.cpp
	IopCounters.cpp
	IopDma.cpp
	IopGte.cpp
	IopHw.cpp
	IopIrq.cpp
	IopMem.cpp
	IopThread/IopChannels.cpp
	IopThread/IopLagControl.cpp
	IopThread/IopLagRules.cpp
	IopThread/IopPlacement.cpp
	IopThread/IopThread.cpp
	IopThread/IopThreadMode.cpp
	IopThread/IopThreadVm.cpp
	PINE.cpp
	Mdec.cpp
	Memory.cpp
	MMI.cpp
	MTGS.cpp
	MTVU.cpp
	no-jit-improvements.cpp
	Patch.cpp
	Pcsx2Config.cpp
	PerformanceMetrics.cpp
	Placement/HostView.cpp
	Placement/ThreadObserver.cpp
	PerGameOverrides.cpp
	Placement/Placement.cpp
	Placement/PlacementApplier.cpp
	Placement/PlacementRuntime.cpp
	Placement/PlacementStore.cpp
	Placement/PlacementController.cpp
	Placement/PlacementDemand.cpp
	Placement/PlacementScore.cpp
	Placement/WaitPolicy.cpp
	PrecompiledHeader.cpp
	R3000A.cpp
	R3000AInterpreter.cpp
	R3000AOpcodeTables.cpp
	R5900.cpp
	R5900IssueModel.cpp
	R5900OpcodeImpl.cpp
	R5900OpcodeTables.cpp
	SaveState.cpp
	SaveStateLegacy.cpp
	ShiftJisToUnicode.cpp
	Sif.cpp
	Sif0.cpp
	Sif1.cpp
	sif2.cpp
	SIO/Sio.cpp
	SIO/Sio2.cpp
	SIO/Sio0.cpp
	SIO/Multitap/MultitapProtocol.cpp
	SIO/Memcard/MemcardBackup.cpp
	SIO/Memcard/MemoryCardFile.cpp
	SIO/Memcard/MemoryCardFolder.cpp
	SIO/Memcard/MemoryCardProtocol.cpp
	SourceLog.cpp
	SPR.cpp
	StateWrapper.cpp
	Vif0_Dma.cpp
	Vif1_Dma.cpp
	Vif1_MFIFO.cpp
	Vif.cpp
	Vif_Codes.cpp
	Vif_Transfer.cpp
	Vif_Unpack.cpp
	VMManager.cpp
	vtlb.cpp
	VU0.cpp
	VUmicro.cpp
	VU0micro.cpp
	VU0microInterp.cpp
	VU1micro.cpp
	VU1microInterp.cpp
	VuCachedInterp.cpp
	arm64/VuPackedAdd.cpp
	arm64/vuaot/VuAotDecode.cpp
	arm64/vuaot/VuAotPipe.cpp
	VU1Trace.cpp
	VUflags.cpp
	vu_capture.cpp
	microVU_Divtrace.cpp
	ee_divtrace.cpp
	VUmicroMem.cpp
	VUops.cpp
)

# Main pcsx2 header
set(pcsx2Headers
	Achievements.h
	Arcade/AcGameFile.h
	Arcade/ArcadeFiles.h
	Arcade/ArcadeInput.h
	Arcade/ArcadeSetup.h
	AutoTune/AutoTuneApplier.h
	AutoTune/AutoTuneController.h
	AutoTune/AutoTuneSampler.h
	AutoTune/AutoTuneStore.h
	Autosave.h
	BuildVersion.h
	Cache.h
	Common.h
	Config.h
	COP0.h
	Counters.h
	Dmac.h
	EECycleRate.h
	EECycleRateController.h
	EECycleRateSampler.h
	FastForwardResolution.h
	EeFpuFormat.h
	EeFpuModel.h
	GameDatabase.h
	Elfheader.h
	FW.h
	GSPace.h
	GameList.h
	Gif.h
	Gif_Unit.h
	GS.h
	GSDumpReplayer.h
	Hardware.h
	Host.h
	Hw.h
	INISettingsInterface.h
	IopBios.h
	IopCounters.h
	IopDma.h
	IopGte.h
	IopHw.h
	IopMem.h
	IopThread/IopChannels.h
	IopThread/EeBridge.h
	IopThread/IopBridge.h
	IopThread/IopPlacement.h
	IopThread/IopThread.h
	IopThread/IopThreadMode.h
	IopThread/IopThreadVm.h
	IopThread/OwnerAsserts.h
	IopThread/SharedWord.h
	LayeredSettingsInterface.h
	LeaderboardEntries.h
	PINE.h
	PineWire.h
	Mdec.h
	MTGS.h
	MTVU.h
	Memory.h
	MemoryTypes.h
	no-jit-improvements.h
	Patch.h
	PerformanceMetrics.h
	Placement/HostView.h
	Placement/ThreadObserver.h
	PerGameOverrides.h
	Placement/Placement.h
	Placement/PlacementApplier.h
	Placement/PlacementRuntime.h
	Placement/PlacementStore.h
	Placement/PlacementController.h
	Placement/PlacementDemand.h
	Placement/PlacementScore.h
	Placement/WaitPolicy.h
	PrecompiledHeader.h
	R3000A.h
	R5900.h
	R5900IssueModel.h
	R5900OpcodeTables.h
	SaveState.h
	SaveStateLegacy.h
	ShaderCacheVersion.h
	Sifcmd.h
	Sif.h
	SIO/Sio.h
	SIO/Sio2.h
	SIO/Sio0.h
	SIO/SioTypes.h
	SIO/Multitap/MultitapProtocol.h
	SIO/Memcard/MemcardBackup.h
	SIO/Memcard/MemoryCardFile.h
	SIO/Memcard/MemoryCardFolder.h
	SIO/Memcard/MemoryCardProtocol.h
	SPR.h
	SupportURLs.h
	StateWrapper.h
	Vif_Dma.h
	vu_capture.h
	microVU_Divtrace.h
	ee_divtrace.h
	Vif.h
	Vif_Unpack.h
	VMManager.h
	vtlb.h
	VU1Trace.h
	VuEfuModel.h
	VUflags.h
	VUmicro.h
	VuMulBand.h
	VuCachedInterp.h
	VuNeonInterp.h
	arm64/VuPackedAdd.h
	arm64/vuaot/VuAotDecode.h
	arm64/vuaot/VuAotMvuTrace.h
	arm64/vuaot/VuAotPipe.h
	VUops.h)

# CDVD sources
set(pcsx2CDVDSources
	CDVD/BlockdumpFileReader.cpp
	CDVD/Ps1CD.cpp
	CDVD/CDVDcommon.cpp
	CDVD/CDVD.cpp
	CDVD/CDVDdiscReader.cpp
	CDVD/CDVDisoReader.cpp
	CDVD/CDVDdiscThread.cpp
	CDVD/FlatFileReader.cpp
	CDVD/InputIsoFile.cpp
	CDVD/IsoHasher.cpp
	CDVD/IsoReader.cpp
	CDVD/OutputIsoFile.cpp
	CDVD/ChdFileReader.cpp
	CDVD/ChdWriter.cpp
	CDVD/ChdWriterImage.cpp
	CDVD/CsoFileReader.cpp
	CDVD/GzippedFileReader.cpp
	CDVD/ThreadedFileReader.cpp
	)

# CDVD headers
set(pcsx2CDVDHeaders
	CDVD/BlockdumpFileReader.h
	CDVD/Ps1CD.h
	CDVD/CDVDcommon.h
	CDVD/CDVD.h
	CDVD/CDVD_internal.h
	CDVD/CDVDdiscReader.h
	CDVD/ChdFileReader.h
	CDVD/ChdWriter.h
	CDVD/CsoFileReader.h
	CDVD/FlatFileReader.h
	CDVD/GzippedFileReader.h
	CDVD/ThreadedFileReader.h
	CDVD/IsoFileFormats.h
	CDVD/IsoHasher.h
	CDVD/IsoReader.h
	CDVD/zlib_indexed.h
	)

# SPU2 sources
set(pcsx2SPU2Sources
	SPU2/ADSR.cpp
	SPU2/Debug.cpp
	SPU2/Dma.cpp
	SPU2/spu2.cpp
	SPU2/ReadInput.cpp
	SPU2/RegTable.cpp
	SPU2/Reverb.cpp
	SPU2/spu2freeze.cpp
	SPU2/spu2freeze-legacy.cpp
	SPU2/spu2sys.cpp
	SPU2/Wavedump_wav.cpp
)

set(pcsx2SPU2SourcesUnshared
	SPU2/Mixer.cpp
	SPU2/ReverbResample.cpp
)

# SPU2 headers
set(pcsx2SPU2Headers
	SPU2/Debug.h
	SPU2/defs.h
	SPU2/Dma.h
	SPU2/interpolate_table.h
	SPU2/spu2.h
	SPU2/regs.h
	SPU2/spdif.h
)

# DEV9 sources
set(pcsx2DEV9Sources
	# Namco System 246/256 arcade board (PCSX2x6); only reached during an arcade session
	DEV9/ACATA.cpp
	DEV9/ACATA_IO.cpp
	DEV9/ACATA_IO_CHD.cpp
	DEV9/ACATAPI.cpp
	DEV9/ACCardFile.cpp
	DEV9/ACCardReader.cpp
	DEV9/ACCORE.cpp
	DEV9/ACJV.cpp
	DEV9/ACMnFlash.cpp
	DEV9/ACRAM.cpp
	DEV9/ACSanwaPrinter.cpp
	DEV9/ACSRAM.cpp
	DEV9/ACUART.cpp
	DEV9/ACUART_GLUE.cpp
	DEV9/AdapterUtils.cpp
	DEV9/ATA/Commands/ATA_Command.cpp
	DEV9/ATA/Commands/ATA_CmdDMA.cpp
	DEV9/ATA/Commands/ATA_CmdExecuteDeviceDiag.cpp
	DEV9/ATA/Commands/ATA_CmdNoData.cpp
	DEV9/ATA/Commands/ATA_CmdPIOData.cpp
	DEV9/ATA/Commands/ATA_CmdSMART.cpp
	DEV9/ATA/Commands/ATA_SCE.cpp
	DEV9/ATA/ATA_Info.cpp
	DEV9/ATA/ATA_State.cpp
	DEV9/ATA/ATA_Transfer.cpp
	DEV9/ATA/HddCreate.cpp
	DEV9/InternalServers/DHCP_Logger.cpp
	DEV9/InternalServers/DHCP_Server.cpp
	DEV9/InternalServers/DNS_Logger.cpp
	DEV9/InternalServers/DNS_Server.cpp
	DEV9/LocalLinkAdapter.cpp
	DEV9/PacketReader/ARP/ARP_Packet.cpp
	DEV9/PacketReader/ARP/ARP_PacketEditor.cpp
	DEV9/PacketReader/IP/ICMP/ICMP_Packet.cpp
	DEV9/PacketReader/IP/TCP/TCP_Options.cpp
	DEV9/PacketReader/IP/TCP/TCP_Packet.cpp
	DEV9/PacketReader/IP/UDP/DHCP/DHCP_Options.cpp
	DEV9/PacketReader/IP/UDP/DHCP/DHCP_Packet.cpp
	DEV9/PacketReader/IP/UDP/DNS/DNS_Classes.cpp
	DEV9/PacketReader/IP/UDP/DNS/DNS_Packet.cpp
	DEV9/PacketReader/IP/UDP/UDP_Packet.cpp
	DEV9/PacketReader/IP/IP_Options.cpp
	DEV9/PacketReader/IP/IP_Packet.cpp
	DEV9/PacketReader/EthernetFrame.cpp
	DEV9/PacketReader/EthernetFrameEditor.cpp
	DEV9/Sessions/BaseSession.cpp
	DEV9/Sessions/ICMP_Session/ICMP_Session.cpp
	DEV9/Sessions/TCP_Session/TCP_Session.cpp
	DEV9/Sessions/TCP_Session/TCP_Session_In.cpp
	DEV9/Sessions/TCP_Session/TCP_Session_Out.cpp
	DEV9/Sessions/UDP_Session/UDP_Common.cpp
	DEV9/Sessions/UDP_Session/UDP_FixedPort.cpp
	DEV9/Sessions/UDP_Session/UDP_Session.cpp
	DEV9/smap.cpp
	DEV9/sockets.cpp
	DEV9/DEV9.cpp
	DEV9/flash.cpp
	DEV9/net.cpp
	)

# libpcap is unavailable on Android and iOS; DEV9 uses Android/AndroidPcapStubs.cpp
# (the stub PCAPAdapter) instead, so the real pcap_io.cpp must NOT be compiled there
# (it references pcap_findalldevs/pcap_open_live/... -> undefined at link, which
# LTO release builds surface even though a debug build's --gc-sections hides it).
# iOS also skips find_package(PCAP) in SearchForStuff.cmake, so PCAP::PCAP doesn't
# even exist to link against there.
if(NOT ANDROID AND NOT IOS)
	list(APPEND pcsx2DEV9Sources DEV9/pcap_io.cpp)
endif()

# DEV9 headers
set(pcsx2DEV9Headers
	DEV9/ACATA.h
	DEV9/ACATA_CMD_RESPONSES
	DEV9/ACATA_internal.h
	DEV9/ACATA_IO_CHD.h
	DEV9/ACATA_IO_WRITES.h
	DEV9/ACATAPI.h
	DEV9/ACCardFile.h
	DEV9/ACCardReader.h
	DEV9/ACCORE.h
	DEV9/ACDEV.h
	DEV9/ACJV.h
	DEV9/ACJV_Inputs.h
	DEV9/ACMACROS.h
	DEV9/ACMnFlash.h
	DEV9/ACNamcoICCard.h
	DEV9/ACRAM.h
	DEV9/ACSanwaCrp.h
	DEV9/ACSanwaPrinter.h
	DEV9/ACSRAM.h
	DEV9/ACUART.h
	DEV9/ACUART_GLUE.h
	DEV9/AdapterUtils.h
	DEV9/ATA/ATA.h
	DEV9/ATA/HddCreate.h
	DEV9/DEV9.h
	DEV9/InternalServers/DHCP_Logger.h
	DEV9/InternalServers/DHCP_Server.h
	DEV9/InternalServers/DNS_Logger.h
	DEV9/InternalServers/DNS_Server.h
	DEV9/net.h
	DEV9/PacketReader/ARP/ARP_Packet.h
	DEV9/PacketReader/ARP/ARP_PacketEditor.h
	DEV9/PacketReader/IP/ICMP/ICMP_Packet.h
	DEV9/PacketReader/IP/TCP/TCP_Options.h
	DEV9/PacketReader/IP/TCP/TCP_Packet.h
	DEV9/PacketReader/IP/UDP/DHCP/DHCP_Options.h
	DEV9/PacketReader/IP/UDP/DHCP/DHCP_Packet.h
	DEV9/PacketReader/IP/UDP/DNS/DNS_Classes.h
	DEV9/PacketReader/IP/UDP/DNS/DNS_Enums.h
	DEV9/PacketReader/IP/UDP/DNS/DNS_Packet.h
	DEV9/PacketReader/IP/UDP/UDP_Packet.h
	DEV9/PacketReader/IP/IP_Address.h
	DEV9/PacketReader/IP/IP_Options.h
	DEV9/PacketReader/IP/IP_Packet.h
	DEV9/PacketReader/IP/IP_Payload.h
	DEV9/PacketReader/EthernetFrame.h
	DEV9/PacketReader/EthernetFrameEditor.h
	DEV9/PacketReader/MAC_Address.h
	DEV9/PacketReader/NetLib.h
	DEV9/PacketReader/Payload.h
	DEV9/pcap_io.h
	DEV9/Sessions/BaseSession.h
	DEV9/Sessions/ICMP_Session/ICMP_Session.h
	DEV9/Sessions/TCP_Session/TCP_Session.h
	DEV9/Sessions/UDP_Session/UDP_Common.h
	DEV9/Sessions/UDP_Session/UDP_FixedPort.h
	DEV9/Sessions/UDP_Session/UDP_BaseSession.h
	DEV9/Sessions/UDP_Session/UDP_Session.h
	DEV9/SimpleQueue.h
	DEV9/smap.h
	DEV9/sockets.h
	DEV9/ThreadSafeMap.h
	)

# USB sources
set(pcsx2USBSources
	USB/USB.cpp
	USB/deviceproxy.cpp
	USB/qemu-usb/bus.cpp
	USB/qemu-usb/core.cpp
	USB/qemu-usb/desc.cpp
	USB/qemu-usb/hid.cpp
	USB/qemu-usb/input-keymap-qcode-to-qnum.cpp
	USB/qemu-usb/usb-ohci.cpp
	USB/shared/ringbuffer.cpp
	USB/usb-eyetoy/cam-jpeg.cpp
	USB/usb-eyetoy/jo_mpeg.cpp
	USB/usb-eyetoy/usb-eyetoy-webcam.cpp
	USB/usb-hid/usb-hid.cpp
	USB/usb-lightgun/guncon2.cpp
	USB/usb-mic/audiodev-cubeb.cpp
	USB/usb-mic/usb-headset.cpp
	USB/usb-mic/usb-mic.cpp
	USB/usb-msd/usb-msd.cpp
	USB/usb-pad/lg/lg_ff.cpp
	USB/usb-pad/usb-buzz.cpp
	USB/usb-pad/usb-gametrak.cpp
	USB/usb-pad/usb-realplay.cpp
	USB/usb-pad/usb-pad-ff.cpp
	USB/usb-pad/usb-pad-sdl-ff.cpp
	USB/usb-pad/usb-pad.cpp
	USB/usb-pad/usb-seamic.cpp
	USB/usb-pad/usb-train.cpp
	USB/usb-pad/usb-trance-vibrator.cpp
	USB/usb-pad/usb-turntable.cpp
	USB/usb-printer/usb-printer.cpp
)

# USB headers
set(pcsx2USBHeaders
	USB/USB.h
	USB/deviceproxy.h
	USB/qemu-usb/USBinternal.h
	USB/qemu-usb/desc.h
	USB/qemu-usb/hid.h
	USB/qemu-usb/input-keymap.h
	USB/qemu-usb/queue.h
	USB/qemu-usb/qusb.h
	USB/shared/ringbuffer.h
	USB/usb-eyetoy/cam-jpeg.h
	USB/usb-eyetoy/jo_mpeg.h
	USB/usb-eyetoy/ov519.h
	USB/usb-eyetoy/usb-eyetoy-webcam.h
	USB/usb-eyetoy/videodev.h
	USB/usb-hid/usb-hid.h
	USB/usb-lightgun/guncon2.h
	USB/usb-mic/audio.h
	USB/usb-mic/audiodev-cubeb.h
	USB/usb-mic/audiodev-noop.h
	USB/usb-mic/audiodev.h
	USB/usb-mic/usb-headset.h
	USB/usb-mic/usb-mic.h
	USB/usb-msd/usb-msd.h
	USB/usb-pad/lg/lg_ff.h
	USB/usb-pad/usb-buzz.h
	USB/usb-pad/usb-gametrak.h
	USB/usb-pad/usb-realplay.h
	USB/usb-pad/usb-pad-sdl-ff.h
	USB/usb-pad/usb-pad.h
	USB/usb-pad/usb-train.h
	USB/usb-pad/usb-trance-vibrator.h
	USB/usb-printer/usb-printer.h
)

# Host PAD
set(pcsx2PADSources
	SIO/Pad/Pad.cpp
	SIO/Pad/PadBase.cpp
	SIO/Pad/PadDualshock2.cpp
	SIO/Pad/PadGuitar.cpp
	SIO/Pad/PadJogcon.cpp
	SIO/Pad/PadNegcon.cpp
	SIO/Pad/PadPopn.cpp
	SIO/Pad/PadScript.cpp
	SIO/Pad/PadNotConnected.cpp
)
set(pcsx2PADHeaders
	SIO/Pad/Pad.h
	SIO/Pad/PadBase.h
	SIO/Pad/PadButtons.h
	SIO/Pad/PadDualshock2.h
	SIO/Pad/PadGuitar.h
	SIO/Pad/PadJogcon.h
	SIO/Pad/PadNegcon.h
	SIO/Pad/PadPopn.h
	SIO/Pad/PadScript.h
	SIO/Pad/PadNotConnected.h
	SIO/Pad/PadTypes.h
)

# GS sources
set(pcsx2GSSourcesUnshared
	GS/GSBlock.cpp
	GS/GSLocalMemoryMultiISA.cpp
	GS/GSXXH.cpp
	GS/Renderers/Common/GSVertexTraceFMM.cpp
	GS/Renderers/HW/GSRendererHWMultiISA.cpp
	GS/Renderers/SW/GSDrawScanline.cpp
	GS/Renderers/SW/GSRasterizer.cpp
	GS/Renderers/SW/GSRendererSW.cpp
)

if(ARCH_X86)
	list(APPEND pcsx2GSSourcesUnshared
		GS/Renderers/SW/GSDrawScanlineCodeGenerator.all.cpp
		GS/Renderers/SW/GSSetupPrimCodeGenerator.all.cpp
	)
elseif(ARCH_ARM64)
	list(APPEND pcsx2GSSourcesUnshared
		GS/Renderers/SW/GSDrawScanlineCodeGenerator.arm64.cpp
		GS/Renderers/SW/GSSetupPrimCodeGenerator.arm64.cpp
	)
endif()

set(pcsx2GSSources
	GS/GS.cpp
	GS/GSCacheFile.cpp
	GS/GSBlockId.cpp
	GS/GSCompileQueue.cpp
	GS/GSClut.cpp
	GS/GSDrawingContext.cpp
	GS/GSDrawingEnvironment.cpp
	GS/GSDump.cpp
	GS/GSDumpBundle.cpp
	GS/GSLocalMemory.cpp
	GS/GSLzma.cpp
	GS/GSPerfMon.cpp
	GS/GSPng.cpp
	GS/GSRingHeap.cpp
	GS/GSLateReads.cpp
	GS/GSState.cpp
	GS/GSTables.cpp
	GS/GSUtil.cpp
	GS/GSVector.cpp
	GS/MultiISA.cpp
	GS/DriverReport/GSDriverReport.cpp
	GS/DriverReport/GSDriverReportActive.cpp
	GS/DriverReport/GSDriverReportClassify.cpp
	GS/DriverReport/GSDriverReportJson.cpp
	GS/DriverReport/GSDriverReportProfile.cpp
	GS/DriverReport/GSDriverReportSystem.cpp
	GS/Renderers/Common/GSDevice.cpp
	GS/Renderers/Common/GSDirtyRect.cpp
	GS/Renderers/Common/GSFieldShiftDetector.cpp
	GS/Renderers/Common/GSFunctionMap.cpp
	GS/Renderers/Common/GSHeadlessPresent.cpp
	# The GPU driver-bug database is keyed on the DRIVER, not the platform: Turnip, PanVK and the
	# Qualcomm blob all ship outside Android too (ARM Linux handhelds — Rocknix, Batocera). Building
	# these only under ANDROID made every rule dead on exactly the hardware we test on, which is how
	# #442 went unmatched. The one Android-only dependency (sys/system_properties.h) is guarded
	# inside GSGPUProfile.cpp.
	GS/Renderers/Common/GSGPUDriverProfile.cpp
	GS/Renderers/Common/GSGPUProfile.cpp
	GS/Renderers/Common/GSGPUProfileMali.cpp
	GS/Renderers/Common/GSGPUProfileAdreno.cpp
	GS/Renderers/Common/GSGPUProfilePowerVR.cpp
	GS/Renderers/Common/GSPassScheduler.cpp
	GS/Renderers/Common/GSRenderer.cpp
	GS/Renderers/Common/GSTexture.cpp
	GS/Renderers/Common/GSVertexTrace.cpp
	GS/Renderers/Null/GSDeviceNone.cpp
	GS/Renderers/Null/GSRendererNull.cpp
	GS/Renderers/HW/GSBurstMemo.cpp
	GS/Renderers/HW/GSDrawRow.cpp
	GS/Renderers/HW/GSDrawLog.cpp
	GS/Renderers/HW/GSHwHack.cpp
	GS/Renderers/HW/GSLineRuns.cpp
	GS/Renderers/HW/GSRendererHW.cpp
	GS/Renderers/HW/GSRendererHWBurstMemo.cpp
	GS/Renderers/HW/GSRendererHWCopyRuns.cpp
	GS/Renderers/HW/GSTextureCache.cpp
	GS/Renderers/HW/GSTextureReplacementLoaders.cpp
	GS/Renderers/HW/GSTextureReplacements.cpp
	GS/Renderers/HW/GSTextureUpscaler.cpp
	GS/Renderers/SW/GSTextureCacheSW.cpp
	)

# The Mali kernel-driver probe for the driver report: MIT-licensed C, Linux and Android only.
if(UNIX AND NOT APPLE)
	list(APPEND pcsx2GSSources GS/DriverReport/mali_kbase_probe.c)
	set_source_files_properties(GS/DriverReport/mali_kbase_probe.c PROPERTIES SKIP_PRECOMPILE_HEADERS ON COMPILE_OPTIONS "-std=c11")
endif()

# GS headers
set(pcsx2GSHeaders
	GS/DriverReport/GSDriverReport.h
	GS/DriverReport/GSDriverReportActive.h
	GS/DriverReport/GSDriverReportClassify.h
	GS/DriverReport/GSDriverReportJson.h
	GS/DriverReport/GSDriverReportProfile.h
	GS/DriverReport/GSDriverReportSystem.h
	GS/GSAlignedClass.h
	GS/GSBlock.h
	GS/GSBackQueue.h
	GS/GSCacheFile.h
	GS/GSClut.h
	GS/GSCompileQueue.h
	GS/GSCompileStats.h
	GS/GSDrawingContext.h
	GS/GSDrawingEnvironment.h
	GS/GSDump.h
	GS/GSDumpBundle.h
	GS/GSExtra.h
	GS/GSFieldShow.h
	GS/PanelClock.h
	GS/PanelRecord.h
	GS/PanelSync.h
	GS/PanelWorkClock.h
	GS/GSGL.h
	GS/GSRegs.h
	GS/GS.h
	GS/GSJobQueue.h
	GS/GSLocalMemory.h
	GS/GSLzma.h
	GS/GSPerfMon.h
	GS/GSPng.h
	GS/GSRingHeap.h
	GS/GSSpriteCover.h
	GS/GSLateReads.h
	GS/GSState.h
	GS/GSVertexKick.h
	GS/GSVertexKickKernel.h
	GS/GSTables.h
	GS/GSUtil.h
	GS/GSVector.h
	GS/GSBlockId.h
	GS/GSXXH.h
	GS/MultiISA.h
	GS/Renderers/Common/GSBlendCarry.h
	GS/Renderers/Common/GSBlendConstantPolicy.h
	GS/Renderers/Common/GSRunsPolicy.h
	GS/Renderers/Common/GSRowEmitter.h
	GS/Renderers/Common/GSRawBindCache.h
	GS/Renderers/Common/GSShortRunTextures.h
	GS/Renderers/Common/GSBackThreadPolicy.h
	GS/Renderers/Common/GSCopyRoadBlendingPolicy.h
	GS/Renderers/Common/GSDynamicFeedbackLoopPolicy.h
	GS/Renderers/Common/GSDevice.h
	GS/Renderers/Common/GSDirtyRect.h
	GS/Renderers/Common/GSDrawRoad.h
	GS/Renderers/Common/GSFastList.h
	GS/Renderers/Common/GSHeadlessPresent.h
	GS/Renderers/Common/GSAlphaBitLogicOp.h
	GS/Renderers/Common/GSRunSnapshot.h
	GS/Renderers/Common/GSReplacementAlphaSnap.h
	GS/Renderers/Common/GSFastStencilShadow.h
	GS/Renderers/Common/GSStencilCounter.h
	GS/Renderers/Common/GSFieldShiftDetector.h
	GS/Renderers/Common/GSFieldShiftPolicy.h
	GS/Renderers/Common/GSFramebufferFetchPolicy.h
	GS/Renderers/Common/GSMeasurementOverrides.h
	GS/Renderers/Common/GSFunctionMap.h
	GS/Renderers/Common/GSGPUProfile.h
	GS/Renderers/Common/GSGPUProfilePrivate.h
	GS/Renderers/Common/GSInterlaceModePolicy.h
	GS/Renderers/Common/GSNativeTexelGridPolicy.h
	GS/Renderers/Common/GSPassScheduler.h
	GS/Renderers/Common/GSPresentationPolicy.h
	GS/Renderers/Common/GSRenderer.h
	GS/Renderers/Common/GSSwPrimRender.h
	GS/Renderers/Common/GSShaderEnums.h
	GS/Renderers/Common/GSSelfReadRoadPolicy.h
	GS/Renderers/Common/GSSnapshotPolicy.h
	GS/Renderers/Common/GSTargetSizePolicy.h
	GS/Renderers/Common/GSStreamRingFlushRange.h
	GS/Renderers/Common/GSStreamRingRegistry.h
	GS/Renderers/Common/GSStreamRingGrowth.h
	GS/Renderers/Common/GSStreamRingMemoryPolicy.h
	GS/Renderers/Common/GSTexture.h
	GS/Renderers/Common/GSVertex.h
	GS/Renderers/Common/LibretroHandoff.h
	GS/Renderers/Common/GSVertexTrace.h
	GS/Renderers/Null/GSDeviceNone.h
	GS/Renderers/Null/GSNullDeviceProfile.h
	GS/Renderers/Null/GSRendererNull.h
	GS/Renderers/HW/GSAlphaKnownBits.h
	GS/Renderers/HW/GSAlphaKnownRects.h
	GS/Renderers/HW/GSDepthCoverage.h
	GS/Renderers/HW/GSDrawAlphaMask.h
	GS/Renderers/HW/GSDrawLog.h
	GS/Renderers/HW/GSHwHack.h
	GS/Renderers/HW/GSDepthWindow.h
	GS/Renderers/HW/GSLineRuns.h
	GS/Renderers/HW/GSBurstMemo.h
	GS/Renderers/HW/GSDrawRow.h
	GS/Renderers/HW/GSDepthFormatMove.h
	GS/Renderers/HW/GSLineWalk.h
	GS/Renderers/HW/GSPointPlace.h
	GS/Renderers/HW/GSRendererHW.h
	GS/Renderers/HW/GSSpriteEdgeSnap.h
	GS/Renderers/HW/GSTexelAddressedDraw.h
	GS/Renderers/HW/GSTextureCache.h
	GS/Renderers/HW/GSTextureReplacements.h
	GS/Renderers/HW/GSTextureUpscaleSupport.h
	GS/Renderers/HW/GSTextureUpscaler.h
	GS/Renderers/HW/GSVertexHW.h
	GS/Renderers/SW/GSBlockWalk.h
	GS/Renderers/SW/GSColourWalk.h
	GS/Renderers/SW/GSCoordinateLag.h
	GS/Renderers/SW/GSCoordinateWalk.h
	GS/Renderers/SW/GSDepthWalk.h
	GS/Renderers/SW/GSLevelOfDetail.h
	GS/Renderers/SW/GSDrawScanlineCodeGenerator.all.h
	GS/Renderers/SW/GSDrawScanline.h
	GS/Renderers/SW/GSNewCodeGenerator.h
	GS/Renderers/SW/GSPerspectivePlane.h
	GS/Renderers/SW/GSStqExtremes.h
	GS/Renderers/SW/GSRasterizer.h
	GS/Renderers/SW/GSRendererSW.h
	GS/Renderers/SW/GSScanlineEnvironment.h
	GS/Renderers/SW/GSVertexQDivide.h
	GS/Renderers/SW/GSSetupPrimCodeGenerator.all.h
	GS/Renderers/SW/GSSwTextureDirty.h
	GS/Renderers/SW/GSSwTargetAlias.h
	GS/Renderers/SW/GSSwTextureReaders.h
	GS/Renderers/SW/GSTextureCacheSW.h
	GS/Renderers/SW/GSVertexSW.h
	)

if(ARCH_X86)
	list(APPEND pcsx2GSHeaders
		GS/GSVector4.h
		GS/GSVector4i.h
		GS/GSVector8.h
		GS/GSVector8i.h
	)
elseif(ARCH_ARM64)
	list(APPEND pcsx2GSHeaders
		GS/GSVector4_arm64.h
		GS/GSVector4i_arm64.h
	)
endif()

if(USE_OPENGL)
	list(APPEND pcsx2GSSources
		GS/Renderers/OpenGL/GLContext.cpp
		GS/Renderers/OpenGL/GLProgram.cpp
		GS/Renderers/OpenGL/GLShaderCache.cpp
		GS/Renderers/OpenGL/GLState.cpp
		GS/Renderers/OpenGL/GLStreamBuffer.cpp
		GS/Renderers/OpenGL/GSDeviceOGL.cpp
		GS/Renderers/OpenGL/GSTextureOGL.cpp
	)
	list(APPEND pcsx2GSHeaders
		GS/Renderers/OpenGL/GLADFunctions.inl
		GS/Renderers/OpenGL/GLContext.h
		GS/Renderers/OpenGL/GLProgram.h
		GS/Renderers/OpenGL/GLShaderCache.h
		GS/Renderers/OpenGL/GLState.h
		GS/Renderers/OpenGL/GLStreamBuffer.h
		GS/Renderers/OpenGL/GSDeviceOGL.h
		GS/Renderers/OpenGL/GSTextureOGL.h
	)
	target_link_libraries(PCSX2_FLAGS INTERFACE glad)

	if(ENABLE_LIBRETRO)
		# Context sharing with the frontend, and the finished-frame handoff that
		# goes with it.
		list(APPEND pcsx2GSSources GS/Renderers/OpenGL/GLLibretro.cpp)
		list(APPEND pcsx2GSHeaders GS/Renderers/OpenGL/GLLibretro.h)
	endif()

	if(WIN32)
		list(APPEND pcsx2GSSources GS/Renderers/OpenGL/GLContextWGL.cpp)
		list(APPEND pcsx2GSHeaders GS/Renderers/OpenGL/GLContextWGL.h)
		target_link_libraries(PCSX2_FLAGS INTERFACE opengl32.lib)
	else()
		# The libretro core builds with X11_API and WAYLAND_API off - it has no
		# window of its own - but it still needs the EGL context class, because
		# the context it renders on is an EGL one shared with the frontend's.
		# (Android adds the same file further down, and CMake drops the repeat.)
		if(X11_API OR WAYLAND_API OR ENABLE_LIBRETRO)
			list(APPEND pcsx2GSSources GS/Renderers/OpenGL/GLContextEGL.cpp)
			list(APPEND pcsx2GSHeaders GS/Renderers/OpenGL/GLContextEGL.h)
		endif()

		if(X11_API)
			list(APPEND pcsx2GSSources GS/Renderers/OpenGL/GLContextEGLX11.cpp)
			list(APPEND pcsx2GSHeaders GS/Renderers/OpenGL/GLContextEGLX11.h)
		endif()

		if(WAYLAND_API)
			list(APPEND pcsx2GSSources GS/Renderers/OpenGL/GLContextEGLWayland.cpp)
			list(APPEND pcsx2GSHeaders GS/Renderers/OpenGL/GLContextEGLWayland.h)

			# We load the Wayland libraries dynamically to avoid a runtime dependency.
			# So, only add the headers, don't link.
			target_include_directories(PCSX2_FLAGS INTERFACE ${Wayland_INCLUDE_DIRS})
		endif()
	endif()
endif()

if(USE_VULKAN)
	list(APPEND pcsx2GSSources
		GS/Renderers/Vulkan/GSDeviceVK.cpp
		GS/Renderers/Vulkan/GSLsfg.cpp
		GS/Renderers/Vulkan/GSRunEmitterVK.cpp
		GS/Renderers/Vulkan/GSTextureVK.cpp
		GS/Renderers/Vulkan/vk_mem_alloc.cpp
		GS/Renderers/Vulkan/VKBuilders.cpp
		GS/Renderers/Vulkan/VKLibretro.cpp
		GS/Renderers/Vulkan/VKLoader.cpp
		GS/DriverReport/GSDriverReportVulkan.cpp
		GS/Renderers/Vulkan/VKShaderCache.cpp
		GS/Renderers/Vulkan/VKStreamBuffer.cpp
		GS/Renderers/Vulkan/VKSwapChain.cpp
	)
	# Frame generation ported from Eden (eden-emu PR #4263).
	#
	# ARMSX2_ENABLE_LSFG arrives as a -D on the CMake command line from the Android gradle
	# flavours, so it is in the cache before any subdirectory is processed. Desktop builds never
	# define it. There, tests/ctest/core compiles these files into its own test program.
	if(ARMSX2_ENABLE_LSFG)
		list(APPEND pcsx2GSSources
			GS/Renderers/Vulkan/FrameGen/FrameGen.cpp
			GS/Renderers/Vulkan/FrameGen/FrameGenPacer.cpp
			GS/Renderers/Vulkan/FrameGen/LosslessDll.cpp
			GS/Renderers/Vulkan/FrameGen/Lsfg4Chain.cpp
			GS/Renderers/Vulkan/FrameGen/LsfgAlpha.cpp
			GS/Renderers/Vulkan/FrameGen/LsfgBeta.cpp
			GS/Renderers/Vulkan/FrameGen/LsfgChain.cpp
			GS/Renderers/Vulkan/FrameGen/LsfgCommon.cpp
			GS/Renderers/Vulkan/FrameGen/LsfgDelta.cpp
			GS/Renderers/Vulkan/FrameGen/LsfgGamma.cpp
			GS/Renderers/Vulkan/FrameGen/LsfgGenerate.cpp
			GS/Renderers/Vulkan/FrameGen/LsfgMipmaps.cpp
			GS/Renderers/Vulkan/FrameGen/LsfgShaders.cpp
			GS/Renderers/Vulkan/FrameGen/LsfgTranslate.cpp
			GS/Renderers/Vulkan/FrameGen/LsfgUtil.cpp
			GS/Renderers/Vulkan/FrameGen/LsfgVkCompat.cpp
		)
		list(APPEND pcsx2GSHeaders
			GS/Renderers/Vulkan/FrameGen/FrameGen.h
			GS/Renderers/Vulkan/FrameGen/FrameGenPacer.h
			GS/Renderers/Vulkan/FrameGen/FrameGenTypes.h
			GS/Renderers/Vulkan/FrameGen/LosslessDll.h
			GS/Renderers/Vulkan/FrameGen/Lsfg4Chain.h
			GS/Renderers/Vulkan/FrameGen/LsfgAlpha.h
			GS/Renderers/Vulkan/FrameGen/LsfgBeta.h
			GS/Renderers/Vulkan/FrameGen/LsfgChain.h
			GS/Renderers/Vulkan/FrameGen/LsfgCommon.h
			GS/Renderers/Vulkan/FrameGen/LsfgDelta.h
			GS/Renderers/Vulkan/FrameGen/LsfgGamma.h
			GS/Renderers/Vulkan/FrameGen/LsfgGenerate.h
			GS/Renderers/Vulkan/FrameGen/LsfgMipmaps.h
			GS/Renderers/Vulkan/FrameGen/LsfgShaders.h
			GS/Renderers/Vulkan/FrameGen/LsfgTranslate.h
			GS/Renderers/Vulkan/FrameGen/LsfgUtil.h
			GS/Renderers/Vulkan/FrameGen/LsfgVkCompat.h
		)
		# The ported sources include each other by bare filename, as they did upstream.
		target_include_directories(PCSX2_FLAGS INTERFACE
			"${CMAKE_CURRENT_SOURCE_DIR}/GS/Renderers/Vulkan/FrameGen")
		# The DXBC translator, for Lossless Scaling 3.3 DLLs and LSFG 4 (LsfgTranslate.cpp). The
		# Android build adds it whenever it turns this on. On PCSX2_FLAGS, not PCSX2: release builds
		# compile the GS sources into PCSX2_LTO, which PRIVATE properties on PCSX2 never reach.
		target_include_directories(PCSX2_FLAGS INTERFACE
			"${CMAKE_CURRENT_SOURCE_DIR}/../platforms/android/app/src/main/cpp/3rdparty/dxbc/armsx2")
		target_link_libraries(PCSX2_FLAGS INTERFACE 3rdparty::dxbc)
	endif()

	# VKLibretro.cpp needs the libretro Vulkan HW-render interface header.
	# Link it PRIVATE to PCSX2 (not the shared PCSX2_FLAGS) so the header path
	# doesn't leak onto every target that consumes PCSX2_FLAGS.
	target_link_libraries(PCSX2 PRIVATE libretro-headers)
	list(APPEND pcsx2GSHeaders
		GS/Renderers/Vulkan/GSDeviceVK.h
		GS/Renderers/Vulkan/GSLsfg.h
		GS/Renderers/Vulkan/GSRunEmitterVK.h
		GS/Renderers/Vulkan/GSTextureVK.h
		GS/Renderers/Vulkan/VKLibretro.h
		GS/Renderers/Vulkan/VKBuilders.h
		GS/Renderers/Vulkan/VKCalibratedTimestamps.h
		GS/Renderers/Vulkan/VKEntryPoints.h
		GS/Renderers/Vulkan/VKEntryPoints.inl
		GS/Renderers/Vulkan/VKLoader.h
		GS/Renderers/Vulkan/VKShaderCache.h
		GS/Renderers/Vulkan/VKStreamBuffer.h
		GS/Renderers/Vulkan/VKSwapChain.h
	)
	target_link_libraries(PCSX2_FLAGS INTERFACE vulkan-headers)
	target_include_directories(PCSX2_FLAGS INTERFACE ${SHADERC_INCLUDE_DIR})
	# The custom-driver splice in VKLoader.cpp, which only the APK build has the
	# library for - the buildbot's Android core build adds no adrenotools, and
	# an unknown target name here becomes a bare -ladrenotools with no include
	# path, which is how that job came to stop on a missing driver.h.
	if(ANDROID AND CMAKE_ANDROID_ARCH_ABI STREQUAL "arm64-v8a" AND ARMSX2_USE_ADRENOTOOLS)
		target_link_libraries(PCSX2_FLAGS INTERFACE adrenotools)
		target_compile_definitions(PCSX2_FLAGS INTERFACE ARMSX2_USE_ADRENOTOOLS)
	endif()
	# VKShaderCache.cpp calls shaderc directly on Android, where every other
	# platform dlopens it, so the library has to be on the link line. The APK
	# links its own vendored `shaderc` target and sets the switch below; the
	# buildbot's core build has only what find_package(Shaderc) found, and
	# stopped on twenty undefined shaderc_* symbols without this.
	if(ANDROID AND NOT ARMSX2_USE_BUNDLED_SHADERC AND TARGET Shaderc::shaderc_shared)
		target_link_libraries(PCSX2_FLAGS INTERFACE Shaderc::shaderc_shared)
	endif()

	# Off Android the shader compiler is dlopened, which means the binary needs a
	# shaderc on the machine it is run on - and on a machine without one the
	# Vulkan renderer fails to build a pipeline and the frontend gets a black
	# screen. Where the static archive was found, link it and call it directly:
	# then the binary carries its own. A shared library is deliberately not
	# linked here, since a hard dependency would stop it loading at all for
	# someone who is happily using the OpenGL renderer.
	#
	# Finding the archive is the whole condition; the frontend is not part of it.
	# The libretro core was simply the first thing to travel to a machine we know
	# nothing about, and the SDL handheld tarball does exactly the same - it too
	# would otherwise dlopen a shaderc that its own dependency set no longer
	# builds. Every build against a shared shaderc is unaffected, because then
	# this does not match.
	if(NOT ANDROID AND TARGET Shaderc::shaderc_shared
			AND SHADERC_LIBRARY MATCHES "shaderc_combined")
		target_link_libraries(PCSX2_FLAGS INTERFACE Shaderc::shaderc_shared)
		target_compile_definitions(PCSX2_FLAGS INTERFACE ARMSX2_LINK_SHADERC)
	endif()
endif()

set(pcsx2GSMetalShaders
	GS/Renderers/Metal/cas.metal
	GS/Renderers/Metal/convert.metal
	GS/Renderers/Metal/present.metal
	GS/Renderers/Metal/merge.metal
	GS/Renderers/Metal/misc.metal
	GS/Renderers/Metal/interlace.metal
	GS/Renderers/Metal/tfx.metal
	GS/Renderers/Metal/fxaa.metal
)

if(WIN32)
	list(APPEND pcsx2DEV9Sources
		DEV9/Win32/pcap_io_win32.cpp
		DEV9/Win32/tap-win32.cpp
	)
	list(APPEND pcsx2DEV9Headers
		DEV9/Win32/pcap_io_win32_funcs.h
		DEV9/Win32/tap.h
	)

	list(APPEND pcsx2USBSources
		USB/usb-eyetoy/cam-windows.cpp
	)
	list(APPEND pcsx2USBHeaders
		USB/usb-eyetoy/cam-windows.h
	)

	list(APPEND pcsx2GSSources
		GS/Renderers/DX11/D3D.cpp
		GS/Renderers/DX11/D3D11ShaderCache.cpp
		GS/Renderers/DX11/GSDevice11.cpp
		GS/Renderers/DX11/GSTexture11.cpp
		GS/Renderers/DX12/D3D12Builders.cpp
		GS/Renderers/DX12/D3D12DescriptorHeapManager.cpp
		GS/Renderers/DX12/D3D12ShaderCache.cpp
		GS/Renderers/DX12/D3D12StreamBuffer.cpp
		GS/Renderers/DX12/GSDevice12.cpp
		GS/Renderers/DX12/GSTexture12.cpp
	)
	list(APPEND pcsx2GSHeaders
		GS/Renderers/DX11/D3D.h
		GS/Renderers/DX11/D3D11ShaderCache.h
		GS/Renderers/DX11/GSDevice11.h
		GS/Renderers/DX11/GSTexture11.h
		GS/Renderers/DX12/D3D12Builders.h
		GS/Renderers/DX12/D3D12DescriptorHeapManager.h
		GS/Renderers/DX12/D3D12ShaderCache.h
		GS/Renderers/DX12/D3D12StreamBuffer.h
		GS/Renderers/DX12/GSDevice12.h
		GS/Renderers/DX12/GSTexture12.h
	)
elseif(LINUX)
	list(APPEND pcsx2USBSources
		USB/usb-eyetoy/cam-linux.cpp
	)
	list(APPEND pcsx2USBHeaders
		USB/usb-eyetoy/cam-linux.h
	)
elseif(APPLE AND NOT CMAKE_SYSTEM_NAME STREQUAL "tvOS" AND NOT ARMSX2_APP_STORE)
	# cam-macos.mm asks AVCaptureDeviceDiscoverySession for
	# AVCaptureDeviceTypeExternalUnknown, which is marked unavailable on tvOS.
	# There it takes the same no-op backend as every other platform without a
	# camera; iOS keeps the one it always had. An App Store build takes the no-op
	# one as well, or Apple asks for a camera purpose string.
	list(APPEND pcsx2USBSources
		USB/usb-eyetoy/cam-macos.mm
	)
	list(APPEND pcsx2USBHeaders
		USB/usb-eyetoy/cam-macos.h
	)
elseif(ANDROID AND NOT ENABLE_LIBRETRO)
	# The app's EyeToy sees through the device's camera (the NDK's camera2). The libretro
	# core keeps the no-op backend: the frontend owns the camera there.
	list(APPEND pcsx2USBSources
		USB/usb-eyetoy/cam-android.cpp
	)
	list(APPEND pcsx2USBHeaders
		USB/usb-eyetoy/cam-android.h
		USB/usb-eyetoy/cam-android-util.h
	)
	target_link_libraries(PCSX2_FLAGS INTERFACE camera2ndk mediandk)
else()
	list(APPEND pcsx2USBSources
		USB/usb-eyetoy/cam-noop.cpp
	)
endif()

# The libretro core's EyeToy films what the FRONTEND hands it through the
# libretro camera interface (cam-libretro.cpp), on every platform, and never
# opens a webcam of its own. It takes the place of the platform backend above;
# a configure with ENABLE_LIBRETRO is a libretro build (the Qt/SDL frontends are
# configured off in it), so the swap is made for the whole PCSX2 library.
if(ENABLE_LIBRETRO)
	list(FILTER pcsx2USBSources EXCLUDE REGEX "USB/usb-eyetoy/cam-(windows|linux|macos|noop)\\.")
	list(FILTER pcsx2USBHeaders EXCLUDE REGEX "USB/usb-eyetoy/cam-(windows|linux|macos)\\.")
	list(APPEND pcsx2USBSources
		USB/usb-eyetoy/cam-libretro.cpp
	)
	list(APPEND pcsx2USBHeaders
		USB/usb-eyetoy/cam-libretro.h
	)
endif()

# IPU sources
set(pcsx2IPUSources
	IPU/IPU.cpp
	IPU/IPU_Fifo.cpp
	IPU/IPUdma.cpp
)

set(pcsx2IPUSourcesUnshared
	IPU/IPU_MultiISA.cpp
	IPU/IPUdither.cpp
	IPU/yuv2rgb.cpp
)

# IPU headers
set(pcsx2IPUHeaders
	IPU/IPU.h
	IPU/IPU_Fifo.h
	IPU/IPU_MultiISA.h
	IPU/IPUdma.h
	IPU/mpeg2_vlc.h
	IPU/yuv2rgb.h
)

if(DISABLE_ADVANCE_SIMD AND ARCH_X86)
	target_compile_definitions(PCSX2 PUBLIC MULTI_ISA_SHARED_COMPILATION)
	if(USE_GCC)
		target_link_options(PCSX2_FLAGS INTERFACE -Wno-odr)
	endif()
	if(WIN32)
		set(compile_options_avx2 /arch:AVX2)
		set(compile_options_avx  /arch:AVX)
	elseif(USE_GCC)
		# GCC can't inline into multi-isa functions if we use march and mtune, but can if we use feature flags
		set(compile_options_avx2 -msse4.1 -mavx -mavx2 -mbmi -mbmi2 -mfma)
		set(compile_options_avx  -msse4.1 -mavx)
		set(compile_options_sse4 -msse4.1)
	else()
		set(compile_options_avx2 -march=haswell -mtune=haswell)
		set(compile_options_avx  -march=sandybridge -mtune=sandybridge)
		set(compile_options_sse4 -msse4.1 -mtune=nehalem)
	endif()
	# ODR violation time!
	# Everything would be fine if we only defined things in cpp files, but C++ tends to like inline functions (STL anyone?)
	# Each ISA will bring with it its own copies of these inline header functions, and the linker gets to choose whichever one it wants!  Not fun if the linker chooses the avx2 version and uses it with everything
	# Thankfully, most linkers don't choose at random.  When presented with a bunch of .o files, most linkers seem to choose the first implementation they see, so make sure you order these from oldest to newest
	# Note: ld64 (macOS's linker) does not act the same way when presented with .a files, unless linked with `-force_load` (cmake WHOLE_ARCHIVE).
	set(is_first_isa "1")
	foreach(isa "sse4" "avx" "avx2")
		add_library(GS-${isa} STATIC ${pcsx2GSSourcesUnshared} ${pcsx2IPUSourcesUnshared} ${pcsx2SPU2SourcesUnshared})
		target_link_libraries(GS-${isa} PRIVATE PCSX2_FLAGS)
		target_compile_definitions(GS-${isa} PRIVATE MULTI_ISA_UNSHARED_COMPILATION=isa_${isa} MULTI_ISA_IS_FIRST=${is_first_isa} ${pcsx2_defs_${isa}})
		target_compile_options(GS-${isa} PRIVATE ${compile_options_${isa}})
		if (${CMAKE_VERSION} VERSION_GREATER_EQUAL 3.24)
			target_link_libraries(PCSX2 PRIVATE $<LINK_LIBRARY:WHOLE_ARCHIVE,GS-${isa}>)
		elseif(APPLE)
			message(FATAL_ERROR "MacOS builds with DISABLE_ADVANCE_SIMD=ON require CMake 3.24")
		else()
			target_link_libraries(PCSX2 PRIVATE GS-${isa})
		endif()
		set(is_first_isa "0")
	endforeach()
else()
	list(APPEND pcsx2GSSources ${pcsx2GSSourcesUnshared})
	list(APPEND pcsx2IPUSources ${pcsx2IPUSourcesUnshared})
	list(APPEND pcsx2SPU2Sources ${pcsx2SPU2SourcesUnshared})
endif()

# DebugTools sources
set(pcsx2DebugToolsSources
	DebugTools/DebugInterface.cpp
	DebugTools/PineModules.cpp
	DebugTools/PineMachine.cpp
	DebugTools/PineInspect.cpp
	DebugTools/PineSession.cpp
	DebugTools/DisassemblyManager.cpp
	DebugTools/ExpressionParser.cpp
	DebugTools/MIPSAnalyst.cpp
	DebugTools/MipsAssembler.cpp
	DebugTools/MipsAssemblerTables.cpp
	DebugTools/MipsStackWalk.cpp
	DebugTools/Breakpoints.cpp
	DebugTools/SymbolGuardian.cpp
	DebugTools/SymbolImporter.cpp
	DebugTools/DisR3000A.cpp
	DebugTools/DisR5900asm.cpp
	DebugTools/DisVU0Micro.cpp
	DebugTools/DisVU1Micro.cpp
	DebugTools/BiosDebugData.cpp)

if(ENABLE_PINE_DEBUGGER)
	list(APPEND pcsx2DebugToolsSources
		DebugTools/PineArtifacts.cpp
		DebugTools/PineFrames.cpp
		DebugTools/PineDraw.cpp
		DebugTools/PineGS.cpp
		DebugTools/PineTrace.cpp
		DebugTools/PineEntry.cpp
		DebugTools/PineImage.cpp
		DebugTools/PineCode.cpp
		DebugTools/PinePacket.cpp
		DebugTools/PineRegister.cpp
		DebugTools/PineStep.cpp
		DebugTools/PineOrder.cpp
		DebugTools/PineCheckpoint.cpp
		DebugTools/PineRetire.cpp
		DebugTools/PineRun.cpp)
endif()

# DebugTools headers
set(pcsx2DebugToolsHeaders
	DebugTools/DebugInterface.h
	DebugTools/PineArtifacts.h
	DebugTools/PineFrames.h
	DebugTools/PineModules.h
	DebugTools/PineDraw.h
	DebugTools/PineGS.h
	DebugTools/PineTrace.h
	DebugTools/PineEntry.h
	DebugTools/PineImage.h
	DebugTools/PineCode.h
	DebugTools/PinePacket.h
	DebugTools/PineRegister.h
	DebugTools/PinePoint.h
	DebugTools/PineStep.h
	DebugTools/PineOrder.h
	DebugTools/PineCheckpoint.h
	DebugTools/PineRetire.h
	DebugTools/PineRun.h
	DebugTools/PineMachine.h
	DebugTools/PineInspect.h
	DebugTools/PineSession.h
	DebugTools/DisassemblyManager.h
	DebugTools/ExpressionParser.h
	DebugTools/MIPSAnalyst.h
	DebugTools/MipsAssembler.h
	DebugTools/MipsAssemblerTables.h
	DebugTools/MipsStackWalk.h
	DebugTools/Breakpoints.h
	DebugTools/SymbolGuardian.h
	DebugTools/SymbolImporter.h
	DebugTools/Debug.h
	DebugTools/DisASM.h
	DebugTools/DisVUmicro.h
	DebugTools/DisVUops.h
	DebugTools/BiosDebugData.h)

set(pcsx2HostSources
	Host/AudioStream.cpp
	Host/CubebAudioStream.cpp
	Host/SDLAudioStream.cpp)

set(pcsx2HostHeaders
	Host/AudioStream.h
	Host/AudioStreamTypes.h)

set(pcsx2ImGuiSources
	ImGui/FullscreenUI.cpp
	ImGui/FullscreenUI_Drivers.cpp
	ImGui/FullscreenUI_OnlinePatches.cpp
	ImGui/FullscreenUI_Packs.cpp
	ImGui/FullscreenUI_Saves.cpp
	ImGui/FullscreenUI_Arcade.cpp
	ImGui/FullscreenUI_Settings.cpp
	ImGui/FullscreenUI_TexturePacks.cpp
	ImGui/FullscreenUIShot.cpp
	ImGui/ImGuiFullscreen.cpp
	ImGui/ImGuiFullscreen_Keyboard.cpp
	ImGui/ImGuiManager.cpp
	ImGui/ImGuiOverlays.cpp
	ImGui/OnScreenKeyboardModel.cpp
)

set(pcsx2ImGuiHeaders
	ImGui/FullscreenUI.h
	ImGui/FullscreenUI_Internal.h
	ImGui/FullscreenUI_PageDwell.h
	ImGui/FullscreenUIShot.h
	ImGui/ImGuiAnimated.h
	ImGui/ImGuiFullscreen.h
	ImGui/ImGuiFullscreen_Keyboard.h
	ImGui/ImGuiManager.h
	ImGui/ImGuiOverlays.h
	ImGui/OnScreenKeyboardModel.h
)

set(pcsx2InputSources
	Input/InputManager.cpp
	Input/InputSource.cpp
	Input/SDLInputSource.cpp
)
set(pcsx2InputHeaders
	Input/AndroidNativeRumble.h
	Input/InputManager.h
	Input/InputSource.h
	Input/SDLInputSource.h
)

# Catalog: the online services (texture packs, covers, driver packs, patches, memory-card
# backups, arcade setup) written once for the Qt and Big Picture UIs. New Catalog files go in
# these two lists; the HTTP transport at the end picks the one backend for this platform.
set(pcsx2CatalogSources
	Catalog/CoverAutoDownload.cpp
	Catalog/CoverDownloadJob.cpp
	Catalog/CoverSources.cpp
	Catalog/DriverPacks.cpp
	Catalog/FileUtil.cpp
	Catalog/HttpFetcher.cpp
	Catalog/Json.cpp
	Catalog/LocalLinkSettings.cpp
	Catalog/PatchRepo.cpp
	Catalog/PnachText.cpp
	Catalog/ResponseCache.cpp
	Catalog/TarGz.cpp
	Catalog/TarZstdExtractor.cpp
	Catalog/TextureArchivePath.cpp
	Catalog/TexturePackCatalog.cpp
	Catalog/TexturePackEngine.cpp
	Catalog/TexturePackInstaller.cpp
	Catalog/TexturePackState.cpp
	Catalog/ZipTextureExtractor.cpp
)
set(pcsx2CatalogHeaders
	Catalog/BlockingAnswer.h
	Catalog/CancelToken.h
	Catalog/CoverAutoDownload.h
	Catalog/CoverDownloadJob.h
	Catalog/CoverSources.h
	Catalog/DriverPacks.h
	Catalog/Fetch.h
	Catalog/FileOps.h
	Catalog/FileUtil.h
	Catalog/HttpFetcher.h
	Catalog/Json.h
	Catalog/LocalLinkSettings.h
	Catalog/PatchRepo.h
	Catalog/PnachText.h
	Catalog/ResponseCache.h
	Catalog/TarGz.h
	Catalog/TarZstdExtractor.h
	Catalog/TextureArchivePath.h
	Catalog/TexturePackCatalog.h
	Catalog/TexturePackEngine.h
	Catalog/TexturePackInstaller.h
	Catalog/TexturePackState.h
	Catalog/ZipTextureExtractor.h
)
# Json.h exposes rapidjson types, so everything that includes it needs the include path.
target_link_libraries(PCSX2_FLAGS INTERFACE rapidjson)
if(WIN32)
	list(APPEND pcsx2CatalogSources Catalog/HttpTransportWinHTTP.cpp)
elseif(ANDROID OR IOS)
	list(APPEND pcsx2CatalogSources Catalog/HttpTransportNone.cpp)
else()
	list(APPEND pcsx2CatalogSources Catalog/HttpTransportCurl.cpp)
	target_link_libraries(PCSX2 PRIVATE CURL::libcurl)
endif()

if(APPLE AND NOT CMAKE_SYSTEM_NAME STREQUAL "tvOS")
	target_sources(PCSX2 PRIVATE VuWeb.mm VuWeb.h VuWebLink.h)
	set_source_files_properties(VuWeb.mm PROPERTIES COMPILE_FLAGS -fobjc-arc SKIP_PRECOMPILE_HEADERS ON)
	target_link_options(PCSX2_FLAGS INTERFACE "SHELL:-framework WebKit")
	target_compile_definitions(PCSX2_FLAGS INTERFACE ENABLE_VU_WEB)
endif()

if(APPLE)
	list(APPEND pcsx2GSSources
		GS/Renderers/Metal/GSDeviceMTL.mm
		GS/Renderers/Metal/GSMTLDeviceInfo.mm
		GS/Renderers/Metal/GSTextureMTL.mm
	)
	list(APPEND pcsx2GSHeaders
		GS/Renderers/Metal/GSDeviceMTL.h
		GS/Renderers/Metal/GSMetalCPPAccessible.h
		GS/Renderers/Metal/GSMTLDeviceInfo.h
		GS/Renderers/Metal/GSMTLSharedHeader.h
		GS/Renderers/Metal/GSMTLShaderCommon.h
		GS/Renderers/Metal/GSTextureMTL.h
	)
endif()

if(WIN32 AND ARCH_X86)
	# RAIntegration is only supported on Windows.
	target_compile_definitions(PCSX2_FLAGS INTERFACE ENABLE_RAINTEGRATION)
	target_link_libraries(PCSX2_FLAGS INTERFACE rainterface)
endif()
if(WIN32)
	list(APPEND pcsx2InputSources
		Input/DInputSource.cpp
		Input/XInputSource.cpp
	)
	list(APPEND pcsx2InputHeaders
		Input/DInputSource.h
		Input/XInputSource.h
	)
endif()

# Linux sources
set(pcsx2LinuxSources
	CDVD/Linux/DriveUtility.cpp
	CDVD/Linux/IOCtlSrc.cpp
	)

set(pcsx2OSXSources
	CDVD/Darwin/DriveUtility.cpp
	CDVD/Darwin/IOCtlSrc.cpp
	)

set(pcsx2FreeBSDSources
	CDVD/Darwin/DriveUtility.cpp
	CDVD/Darwin/IOCtlSrc.cpp
	)

# Linux headers
set(pcsx2LinuxHeaders
	)

# ps2 sources
set(pcsx2ps2Sources
	ps2/BiosTools.cpp
	ps2/pgif.cpp
	ps2/Iop/IopHwRead.cpp
	ps2/Iop/IopHwWrite.cpp
	ps2/Iop/PsxBios.cpp)

# ps2 headers
set(pcsx2ps2Headers
	ps2/BiosTools.h
	ps2/eeHwTraceLog.inl
	ps2/pgif.h
	ps2/HwInternal.h
	ps2/Iop/IopHw_Internal.h)

# RDebug sources
set(pcsx2RDebugSources
	RDebug/deci2.cpp
	RDebug/deci2_dbgp.cpp
	RDebug/deci2_dcmp.cpp
	RDebug/deci2_drfp.cpp
	RDebug/deci2_iloadp.cpp
	RDebug/deci2_netmp.cpp
	RDebug/deci2_ttyp.cpp)

# RDebug headers
set(pcsx2RDebugHeaders
	RDebug/deci2_dbgp.h
	RDebug/deci2_dcmp.h
	RDebug/deci2_drfp.h
	RDebug/deci2.h
	RDebug/deci2_iloadp.h
	RDebug/deci2_netmp.h
	RDebug/deci2_ttyp.h)

# Recording sources
set(rec_src "Recording")
set(rec_vp_src "${rec_src}/VirtualPad")
set(pcsx2RecordingSources
	${rec_src}/InputRecording.cpp
	${rec_src}/InputRecordingControls.cpp
	${rec_src}/InputRecordingFile.cpp
	${rec_src}/PadData.cpp
	${rec_src}/Utilities/InputRecordingLogger.cpp
)

# Recording headers
set(pcsx2RecordingHeaders
	${rec_src}/InputRecording.h
	${rec_src}/InputRecordingControls.h
	${rec_src}/InputRecordingFile.h
	${rec_src}/PadData.h
	${rec_src}/Utilities/InputRecordingLogger.h
)

# Windows sources
set(pcsx2WindowsSources
	CDVD/Windows/DriveUtility.cpp
	CDVD/Windows/IOCtlSrc.cpp
	windows/Optimus.cpp
)

# x86 sources
set(pcsx2x86Sources
	x86/BaseblockEx.cpp
	x86/iCOP0.cpp
	x86/iCore.cpp
	x86/iFPU.cpp
	x86/iFPUd.cpp
	x86/iMMI.cpp
	x86/iR3000A.cpp
	x86/iR3000Atables.cpp
	x86/iR5900Analysis.cpp
	x86/iR5900Misc.cpp
	x86/ix86-32/iCore.cpp
	x86/ix86-32/iR5900.cpp
	x86/ix86-32/iR5900Arit.cpp
	x86/ix86-32/iR5900AritImm.cpp
	x86/ix86-32/iR5900Branch.cpp
	x86/ix86-32/iR5900Jump.cpp
	x86/ix86-32/iR5900LoadStore.cpp
	x86/ix86-32/iR5900Move.cpp
	x86/ix86-32/iR5900MultDiv.cpp
	x86/ix86-32/iR5900Shift.cpp
	x86/ix86-32/iR5900Templates.cpp
	x86/ix86-32/recVTLB.cpp
	x86/Vif_Dynarec.cpp
	x86/Vif_UnpackSSE.cpp
	)

# x86 headers
set(pcsx2x86Headers
	x86/BaseblockEx.h
	x86/iCore.h
	x86/iR3000A.h
	x86/iR5900.h
	x86/iR5900Analysis.h
	x86/microVU_Alloc.inl
	x86/microVU_Analyze.inl
	x86/microVU_Branch.inl
	x86/microVU_Clamp.inl
	x86/microVU_Compile.inl
	x86/microVU.cpp
	x86/microVU_Execute.inl
	x86/microVU_Flags.inl
	x86/microVU.h
	x86/microVU_IR.h
	x86/microVU_Log.inl
	x86/microVU_Lower.inl
	x86/microVU_Macro.inl
	x86/microVU_Misc.h
	x86/microVU_Misc.inl
	x86/microVU_Profiler.h
	x86/microVU_Tables.inl
	x86/microVU_Upper.inl
	x86/newVif.h
	x86/Vif_UnpackSSE.h
	x86/R5900_Profiler.h
	)

# ARM64
set(pcsx2arm64Sources
	arm64/AsmHelpers.cpp
	arm64/BlockLut-arm64.cpp
	arm64/FPU-divunit-arm64.cpp
	arm64/iCore-arm64.cpp
	arm64/iR3000A-arm64.cpp
	arm64/iR3000Atables-arm64.cpp
	arm64/iR5900-arm64.cpp
	arm64/iR5900Templates-arm64.cpp
	arm64/RecCrashReport-arm64.cpp
	arm64/RecErrorReport-arm64.cpp
	x86/BaseblockEx.cpp  # arch-neutral baseblock manager, shared with the x86 build
	arm64/iR5900Arit-arm64.cpp
	arm64/iR5900AritImm-arm64.cpp
	arm64/iR5900Branch-arm64.cpp
	arm64/iR5900Jump-arm64.cpp
	arm64/iR5900LoadStore-arm64.cpp
	arm64/recVTLB-arm64.cpp
	arm64/iR5900Move-arm64.cpp
	arm64/iR5900MultDiv-arm64.cpp
	arm64/iR5900Shift-arm64.cpp
	arm64/iR5900Misc-arm64.cpp
	arm64/iCOP2-arm64.cpp
	arm64/iCOP0-arm64.cpp
	arm64/iFPU-arm64.cpp
	arm64/iFPUd-arm64.cpp
	arm64/iMMI-arm64.cpp
	arm64/Vif_Dynarec.cpp
	arm64/Vif_UnpackNEON.cpp
	arm64/RecStubs.cpp
	arm64/microVU-arm64.cpp
	arm64/microVU_JumpTable-arm64.cpp
	arm64/vuaot/VuAotBackground.cpp
	arm64/vuaot/VuAotGraph.cpp
	arm64/vuaot/VuAotIR.cpp
	arm64/vuaot/VuAotKernels.cpp
	arm64/vuaot/VuAotLower.cpp
	arm64/vuaot/VuAotMvuTrace.cpp
	arm64/vuaot/VuAotTier.cpp
	arm64/vuaot/VuAotRegion.cpp
	x86/iR5900Analysis.cpp  # arch-neutral EE instruction-liveness analysis, shared with the x86 build
	)

set(pcsx2arm64Headers
	arm64/AsmHelpers.h
	arm64/BlockLut-arm64.h
	arm64/FPU-divunit-arm64.h
	arm64/iCore-arm64.h
	arm64/iR3000A-arm64.h
	arm64/RecCrashReport-arm64.h
	arm64/RecErrorReport-arm64.h
	arm64/iR5900-arm64.h
	arm64/iR5900Analysis.h
	arm64/microVU-arm64.h
	arm64/microVU_ChunkPack-arm64.inl
	arm64/microVU_ChunkStore-arm64.h
	arm64/microVU_ChunkStore-arm64.inl
	arm64/microVU_Persist-arm64.h
	arm64/microVU_Persist-arm64.inl
	arm64/microVU_ProgCache-arm64.h
	arm64/microVU_ProgCache-arm64.inl
	arm64/vuaot/microVU_VuAot-arm64.inl
	arm64/microVU_Misc-arm64.h
	arm64/VuFmacFlags-arm64.h
	arm64/microVU_JumpTable-arm64.h
	arm64/vuaot/VuAotBackground.h
	arm64/vuaot/VuAotGraph.h
	arm64/vuaot/VuAotIR.h
	arm64/vuaot/VuAotKernels.h
	arm64/vuaot/VuAotLive.h
	arm64/vuaot/VuAotLower.h
	arm64/vuaot/VuAotTier.h
	arm64/vuaot/VuAotRegion.h
)

# Mobile (arm64) platform sources, relocated from the former android/iOS core
# forks (refresh-experimental / iOS-refresh). Source wiring only: real NDK /
# Xcode builds are required to validate include paths and link deps.
# tvOS is the same platform as far as this build is concerned: no libpcap, no
# OpenGL, Metal for the GS, and the same Apple embedded rules about what a
# process may map and load. The buildbot's templates already pass -DIOS=ON for
# both, so the `NOT IOS` guards elsewhere cover tvOS; this is the other half of
# that, and without it a tvOS link is short the PCAPAdapter stubs.
if(CMAKE_SYSTEM_NAME STREQUAL "iOS" OR CMAKE_SYSTEM_NAME STREQUAL "tvOS")
	set(ARMSX2_IOS TRUE)
endif()

# NEON-optimised SPU2 mixer/reverb: compiled on every arm64 target. spu2.cpp
# calls SPU2::RegisterNEONBackend() under `#if defined(__aarch64__) ||
# defined(_M_ARM64)` (all arm64 builds, not just mobile), so the definition in
# spu2_neon.cpp must be built wherever that guard is live — otherwise desktop
# arm64 (macOS/Windows arm64) link with an undefined symbol. The file itself is
# self-gated by the same arm64 macro and compiles to nothing on x86. ANDROID /
# ARMSX2_IOS are kept as belt-and-suspenders so the mobile targets that already
# built this file keep doing so regardless of how they set ARCH_ARM64.
if(ARCH_ARM64 OR ANDROID OR ARMSX2_IOS)
	list(APPEND pcsx2SPU2Sources
		SPU2/spu2_neon.cpp)
	list(APPEND pcsx2SPU2Headers
		SPU2/spu2_neon.h)
endif()

if(ANDROID)
	list(APPEND pcsx2GSSources
		GS/Renderers/OpenGL/GLContextEGL.cpp
		GS/Renderers/OpenGL/GLContextEGLAndroid.cpp)
	list(APPEND pcsx2GSHeaders
		GS/Renderers/OpenGL/GLContextEGL.h
		GS/Renderers/OpenGL/GLContextEGLAndroid.h)
	list(APPEND pcsx2Sources
		Android/AndroidStubs.cpp
		Android/AndroidPcapStubs.cpp)
	# AndroidHostStubs.cpp defines g_host_hotkeys and Host::SetMouseLock, which
	# pcsx2-libretro/Main.cpp defines for itself - it is the frontend here. The
	# file's own comment expects archive semantics to leave the object out of a
	# link that does not reference it, but the libretro build configures with
	# DISABLE_ADVANCE_SIMD, which makes PCSX2 an OBJECT library (see the top of
	# this file), and then every object goes into the core:
	#
	#   ld.lld: error: duplicate symbol: Host::SetMouseLock(bool)
	#   ld.lld: error: duplicate symbol: g_host_hotkeys
	#
	# So it belongs to the frontends that have no definitions of their own.
	if(NOT ENABLE_LIBRETRO)
		list(APPEND pcsx2Sources
			Android/AndroidHostStubs.cpp)
	endif()
	# Oboe is the Android audio backend consumed by Host/OboeAudioStream.cpp.
	# Only the APK build has the library - its SearchForStuff adds the vendored
	# 3rdparty/oboe - so this is behind a switch that build sets; the libretro
	# core takes its audio from the frontend and stopped on <oboe/Oboe.h>. The
	# `oboe` target exports its include/ dir as PUBLIC, so linking it into
	# PCSX2_FLAGS propagates the header to the PCSX2 translation units.
	# (android/log libs are already linked on the emucore target in the Android
	# entry CMakeLists, so only oboe is needed here.)
	if(ARMSX2_USE_OBOE)
		list(APPEND pcsx2HostSources
			Host/OboeAudioStream.cpp)
		# The emulated PS2 mic (SingStar et al.) needs a host audio *input* device. On Android that is
		# Oboe/AAudio, so the usb-mic stack gets its own oboe-backed AudioDevice next to cubeb's; the
		# factory in usb-mic.cpp picks it via ARMSX2_USE_OBOE. The header is listed conditionally too,
		# so desktop IDEs don't see an <oboe/Oboe.h> include they can't resolve.
		list(APPEND pcsx2USBSources
			USB/usb-mic/audiodev-oboe.cpp)
		list(APPEND pcsx2USBHeaders
			USB/usb-mic/audiodev-oboe.h)
		target_link_libraries(PCSX2_FLAGS INTERFACE
			oboe)
		target_compile_definitions(PCSX2_FLAGS INTERFACE ARMSX2_USE_OBOE)
	endif()
endif()

if(ARMSX2_IOS)
	list(APPEND pcsx2Sources
		MacOSStubs.cpp
		# iOS has no libpcap, so pcap_io.cpp is excluded above; reuse the (platform-
		# agnostic) Android stub to supply the PCAPAdapter definitions DEV9 references.
		Android/AndroidPcapStubs.cpp)
	# MacOSStubs.cpp holds the CocoaTools stubs every iOS and tvOS build
	# compiles. A core also needs what AppleEmbeddedStubs.cpp adds: the
	# optical drive CDVDdiscReader names, the sound CocoaTools would have
	# played, and the downloader there is no libcurl for. The iOS app answers
	# for all of it in platforms/ios/Runtime (HostImpls.mm and
	# PlaySoundAsync.mm), and two definitions of each is a duplicate
	# symbol at link.
	if(ENABLE_LIBRETRO)
		list(APPEND pcsx2Sources
			Apple/AppleEmbeddedStubs.cpp)
	endif()
endif()

# These ones benefit a lot from LTO
set(pcsx2LTOSources
	${pcsx2Sources}
	${pcsx2Headers}
	${pcsx2IPUSources}
	${pcsx2IPUHeaders}
	${pcsx2SPU2Sources}
	${pcsx2SPU2Headers}
	${pcsx2GSSources}
	${pcsx2GSHeaders}
)

if(ARCH_X86)
	list(APPEND pcsx2LTOSources ${pcsx2x86Sources} ${pcsx2x86Headers})
	target_link_libraries(PCSX2_FLAGS INTERFACE zydis)
elseif(ARCH_ARM64)
	list(APPEND pcsx2LTOSources ${pcsx2arm64Sources} ${pcsx2arm64Headers})
	target_link_libraries(PCSX2_FLAGS INTERFACE vixl)
endif()

if(LTO_PCSX2_CORE)
	add_library(PCSX2_LTO ${pcsx2LTOSources})
	if (DISABLE_ADVANCE_SIMD)
		target_compile_definitions(PCSX2_LTO PRIVATE MULTI_ISA_SHARED_COMPILATION)
	endif()
	target_link_libraries(PCSX2_LTO PRIVATE PCSX2_FLAGS)
	if(USE_VULKAN)
		# VKLibretro.cpp lives in the GS sources, which move to PCSX2_LTO under
		# LTO_PCSX2_CORE. The libretro-headers include path is attached to PCSX2
		# (target_link_libraries above), but PCSX2_LTO is a *dependency* of PCSX2
		# so that PRIVATE include never reaches it — attach it directly, or
		# VKLibretro.cpp can't find libretro_vulkan.h under LTO.
		target_link_libraries(PCSX2_LTO PRIVATE libretro-headers)
	endif()
	target_link_libraries(PCSX2 PRIVATE PCSX2_LTO)
	set_target_properties(PCSX2_LTO PROPERTIES INTERPROCEDURAL_OPTIMIZATION true)
	fixup_file_properties(PCSX2_LTO)
else()
	target_sources(PCSX2 PRIVATE ${pcsx2LTOSources})
endif()

# The repository root. Not CMAKE_SOURCE_DIR: the Android build's top level is
# platforms/android/app/src/main/cpp.
set(ARMSX2_REPO_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/..")

# Files from bin/resources, compiled in. When a file is compiled in, the readers
# use that copy and ignore the resources directory. The libretro core gets a
# system directory from the frontend with nothing guaranteed in it. Android used
# to copy these files into the user's data folder, rewriting them on each update,
# and some phones then read the new copies back empty until a reboot. The APK
# no longer packs them, so Android always embeds, whatever an older build
# directory has cached for the option.
option(ARMSX2_EMBED_RESOURCES
	"Compile the GS shaders and the game database into the binary, so no resources directory is required at runtime"
	${ENABLE_LIBRETRO})

if(ARMSX2_EMBED_RESOURCES OR ANDROID)
	set(ARMSX2_RESOURCE_ROOT "${ARMSX2_REPO_ROOT}/bin/resources")
	set(ARMSX2_EMBEDDED_RESOURCE_DIRS shaders/common shaders/opengl shaders/vulkan)
	# GameIndex.yaml is 2.7 MB of YAML and worth every byte: without it no game
	# gets its fixes, patches or memcard filters, and nothing says why.
	set(ARMSX2_EMBEDDED_RESOURCE_FILES GameIndex.yaml)
	# The app packs no copy of the mobile GameDB overlay or of the patches; the core carries them.
	if(ANDROID)
		list(APPEND ARMSX2_EMBEDDED_RESOURCE_FILES
			"armsx2_overrides.yaml=${ARMSX2_REPO_ROOT}/bin/resources-overlay/armsx2_overrides.yaml"
			"patches.zip=${ARMSX2_REPO_ROOT}/bin/resources-overlay/patches.zip")
	endif()

	# CONFIGURE_DEPENDS: a glob runs at configure time, so a shader added later
	# would be left out of the embedded set until something else triggered a
	# reconfigure - and the only machine that would notice is one with no
	# resources directory, which is the case this exists for.
	foreach(dir IN LISTS ARMSX2_EMBEDDED_RESOURCE_DIRS)
		file(GLOB found CONFIGURE_DEPENDS RELATIVE "${ARMSX2_RESOURCE_ROOT}" "${ARMSX2_RESOURCE_ROOT}/${dir}/*")
		list(APPEND ARMSX2_EMBEDDED_RESOURCE_FILES ${found})
	endforeach()
	list(SORT ARMSX2_EMBEDDED_RESOURCE_FILES)

	# Only Android and iOS have a patches.zip in the tree - the Qt, macOS and Windows workflows
	# download it from the pcsx2_patches releases when they package. Fetch it
	# here too, so a core built on its own still has the widescreen and
	# no-interlacing patches its core options offer. Best effort: no network, no
	# patches, rather than no build.
	option(ARMSX2_EMBED_PATCHES "Fetch patches.zip and compile it in as well" ON)
	set(ARMSX2_PATCHES_ZIP "" CACHE FILEPATH
		"A patches.zip to embed instead of downloading one")
	set(ARMSX2_PATCHES_ZIP_URL
		"https://github.com/PCSX2/pcsx2_patches/releases/latest/download/patches.zip"
		CACHE STRING "Where to fetch patches.zip when none is given")

	# Android embeds its own copy, above.
	if(ARMSX2_EMBED_PATCHES AND NOT ANDROID)
		if(ARMSX2_PATCHES_ZIP AND EXISTS "${ARMSX2_PATCHES_ZIP}")
			set(_patches_zip "${ARMSX2_PATCHES_ZIP}")
		else()
			set(_patches_zip "${CMAKE_CURRENT_BINARY_DIR}/patches.zip")
			if(NOT EXISTS "${_patches_zip}")
				message(STATUS "Fetching patches.zip from ${ARMSX2_PATCHES_ZIP_URL}")
				file(DOWNLOAD "${ARMSX2_PATCHES_ZIP_URL}" "${_patches_zip}"
					STATUS _patches_status TIMEOUT 120 SHOW_PROGRESS)
				list(GET _patches_status 0 _patches_result)
				if(NOT _patches_result EQUAL 0)
					list(GET _patches_status 1 _patches_error)
					message(WARNING "patches.zip could not be fetched (${_patches_error}); "
						"the core will have no built-in patches")
					file(REMOVE "${_patches_zip}")
					unset(_patches_zip)
				endif()
			endif()
		endif()
	endif()

	if(DEFINED _patches_zip)
		list(APPEND ARMSX2_EMBEDDED_RESOURCE_FILES "patches.zip=${_patches_zip}")
	endif()

	set(ARMSX2_EMBEDDED_RESOURCES_CPP "${CMAKE_CURRENT_BINARY_DIR}/EmbeddedResources.cpp")
	set(ARMSX2_EMBEDDED_RESOURCE_INPUTS "")
	foreach(entry IN LISTS ARMSX2_EMBEDDED_RESOURCE_FILES)
		if(entry MATCHES "^[^=]+=(.+)$")
			list(APPEND ARMSX2_EMBEDDED_RESOURCE_INPUTS "${CMAKE_MATCH_1}")
		else()
			list(APPEND ARMSX2_EMBEDDED_RESOURCE_INPUTS "${ARMSX2_RESOURCE_ROOT}/${entry}")
		endif()
	endforeach()

	# The names go through a file, not -D: a CMake list on a command line has to
	# survive both the generator's quoting and CMake's own, and does not.
	set(ARMSX2_EMBEDDED_RESOURCE_LIST_FILE "${CMAKE_CURRENT_BINARY_DIR}/EmbeddedResources.list")
	string(REPLACE ";" "\n" ARMSX2_EMBEDDED_RESOURCE_LIST_TEXT "${ARMSX2_EMBEDDED_RESOURCE_FILES}")
	file(WRITE "${ARMSX2_EMBEDDED_RESOURCE_LIST_FILE}" "${ARMSX2_EMBEDDED_RESOURCE_LIST_TEXT}\n")

	add_custom_command(
		OUTPUT "${ARMSX2_EMBEDDED_RESOURCES_CPP}"
		COMMAND ${CMAKE_COMMAND}
			-DOUT=${ARMSX2_EMBEDDED_RESOURCES_CPP}
			-DROOT=${ARMSX2_RESOURCE_ROOT}
			-DLIST=${ARMSX2_EMBEDDED_RESOURCE_LIST_FILE}
			-P "${ARMSX2_REPO_ROOT}/cmake/EmbedResources.cmake"
		DEPENDS ${ARMSX2_EMBEDDED_RESOURCE_INPUTS}
			"${ARMSX2_EMBEDDED_RESOURCE_LIST_FILE}"
			"${ARMSX2_REPO_ROOT}/cmake/EmbedResources.cmake"
		COMMENT "Embedding the resources"
		VERBATIM)

	target_sources(PCSX2 PRIVATE
		"${ARMSX2_EMBEDDED_RESOURCES_CPP}"
		EmbeddedResources.h)
	target_compile_definitions(PCSX2_FLAGS INTERFACE ARMSX2_EMBEDDED_RESOURCES)
endif()

# The GS caches' build identity: a hash of the GS code and the shader sources (see
# cmake/GSCacheBuildId.cmake). Source files only, by extension, and never a dotfile or a symlink, so
# editor backups and lock files cannot change it. An edit to a listed file reruns the hash through
# DEPENDS. A file added or removed changes its directory's modification time, and the directories are
# configure dependencies, so CMake reruns and the list follows; this keeps a dry run clean, which a
# CONFIGURE_DEPENDS glob does not. The list goes through a file for the same reason as the embedded
# resources' list.
set(ARMSX2_GS_CACHE_ID_EXTENSIONS cpp c h hpp inl mm glsl hlsl fx metal)
set(ARMSX2_GS_CACHE_ID_INPUTS "")
set(ARMSX2_GS_CACHE_ID_DIRS "")
foreach(root IN ITEMS "${ARMSX2_REPO_ROOT}/pcsx2/GS" "${ARMSX2_REPO_ROOT}/bin/resources/shaders")
	file(GLOB_RECURSE entries LIST_DIRECTORIES true "${root}/*")
	list(APPEND ARMSX2_GS_CACHE_ID_DIRS "${root}")
	foreach(f IN LISTS entries)
		get_filename_component(name "${f}" NAME)
		if(IS_SYMLINK "${f}" OR name MATCHES "^\\.")
			continue()
		endif()
		if(IS_DIRECTORY "${f}")
			list(APPEND ARMSX2_GS_CACHE_ID_DIRS "${f}")
			continue()
		endif()
		get_filename_component(ext "${f}" LAST_EXT)
		string(REGEX REPLACE "^\\." "" ext "${ext}")
		if(ext IN_LIST ARMSX2_GS_CACHE_ID_EXTENSIONS)
			list(APPEND ARMSX2_GS_CACHE_ID_INPUTS "${f}")
		endif()
	endforeach()
endforeach()
list(APPEND ARMSX2_GS_CACHE_ID_INPUTS "${ARMSX2_REPO_ROOT}/pcsx2/ShaderCacheVersion.h")
list(SORT ARMSX2_GS_CACHE_ID_INPUTS)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${ARMSX2_GS_CACHE_ID_DIRS})
set(ARMSX2_GS_CACHE_ID_REL "")
foreach(f IN LISTS ARMSX2_GS_CACHE_ID_INPUTS)
	file(RELATIVE_PATH rel "${ARMSX2_REPO_ROOT}" "${f}")
	string(APPEND ARMSX2_GS_CACHE_ID_REL "${rel}\n")
endforeach()
set(ARMSX2_GS_CACHE_ID_DIR "${CMAKE_CURRENT_BINARY_DIR}/gs_cache_id")
# Rewritten only when the list changes, so a reconfigure does not rehash for nothing.
set(ARMSX2_GS_CACHE_ID_OLD "")
if(EXISTS "${ARMSX2_GS_CACHE_ID_DIR}/inputs.list")
	file(READ "${ARMSX2_GS_CACHE_ID_DIR}/inputs.list" ARMSX2_GS_CACHE_ID_OLD)
endif()
if(NOT ARMSX2_GS_CACHE_ID_OLD STREQUAL ARMSX2_GS_CACHE_ID_REL)
	file(WRITE "${ARMSX2_GS_CACHE_ID_DIR}/inputs.list" "${ARMSX2_GS_CACHE_ID_REL}")
endif()
add_custom_command(
	OUTPUT "${ARMSX2_GS_CACHE_ID_DIR}/gs_cache_build_id.h"
	COMMAND ${CMAKE_COMMAND}
		-DOUT=${ARMSX2_GS_CACHE_ID_DIR}/gs_cache_build_id.h
		-DROOT=${ARMSX2_REPO_ROOT}
		-DLIST=${ARMSX2_GS_CACHE_ID_DIR}/inputs.list
		-P "${ARMSX2_REPO_ROOT}/cmake/GSCacheBuildId.cmake"
	DEPENDS ${ARMSX2_GS_CACHE_ID_INPUTS}
		"${ARMSX2_GS_CACHE_ID_DIR}/inputs.list"
		"${ARMSX2_REPO_ROOT}/cmake/GSCacheBuildId.cmake"
	COMMENT "Hashing the GS sources for the shader cache identity"
	VERBATIM)
target_sources(PCSX2 PRIVATE "${ARMSX2_GS_CACHE_ID_DIR}/gs_cache_build_id.h")
# What a recorded Vulkan pipeline key's bits mean (cmake/GSKeyLayoutId.cmake): the key lists are named by
# it, not by the build identity, so they survive the builds that leave the selectors alone.
set(ARMSX2_GS_KEY_LAYOUT_INPUTS
	"${ARMSX2_REPO_ROOT}/pcsx2/GS/Renderers/Common/GSDevice.h"
	"${ARMSX2_REPO_ROOT}/pcsx2/GS/Renderers/Common/GSShaderEnums.h"
	"${ARMSX2_REPO_ROOT}/pcsx2/GS/Renderers/Common/GSAlphaBitLogicOp.h"
	"${ARMSX2_REPO_ROOT}/pcsx2/GS/Renderers/Vulkan/GSDeviceVK.h")
string(JOIN "|" ARMSX2_GS_KEY_LAYOUT_ARG ${ARMSX2_GS_KEY_LAYOUT_INPUTS})
add_custom_command(
	OUTPUT "${ARMSX2_GS_CACHE_ID_DIR}/gs_key_layout_id.h"
	COMMAND ${CMAKE_COMMAND}
		-DOUT=${ARMSX2_GS_CACHE_ID_DIR}/gs_key_layout_id.h
		"-DFILES=${ARMSX2_GS_KEY_LAYOUT_ARG}"
		-P "${ARMSX2_REPO_ROOT}/cmake/GSKeyLayoutId.cmake"
	DEPENDS ${ARMSX2_GS_KEY_LAYOUT_INPUTS} "${ARMSX2_REPO_ROOT}/cmake/GSKeyLayoutId.cmake"
	COMMENT "Hashing the TFX pipeline key layout"
	VERBATIM)
target_sources(PCSX2 PRIVATE "${ARMSX2_GS_CACHE_ID_DIR}/gs_key_layout_id.h")
set_source_files_properties(GS/GSCacheFile.cpp PROPERTIES
	OBJECT_DEPENDS "${ARMSX2_GS_CACHE_ID_DIR}/gs_cache_build_id.h;${ARMSX2_GS_CACHE_ID_DIR}/gs_key_layout_id.h"
	INCLUDE_DIRECTORIES "${ARMSX2_GS_CACHE_ID_DIR}")

# common Sources
target_sources(PCSX2 PRIVATE
	${pcsx2CDVDSources}
	${pcsx2CDVDHeaders}
	${pcsx2DEV9Sources}
	${pcsx2DEV9Headers}
	${pcsx2PADHeaders}
	${pcsx2PADSources}
	${pcsx2RecordingSources}
	${pcsx2DebugToolsSources}
	${pcsx2DebugToolsHeaders}
	${pcsx2HostSources}
	${pcsx2HostHeaders}
	${pcsx2ImGuiSources}
	${pcsx2ImGuiHeaders}
	${pcsx2InputSources}
	${pcsx2InputHeaders}
	${pcsx2CatalogSources}
	${pcsx2CatalogHeaders}
	${pcsx2ps2Sources}
	${pcsx2ps2Headers}
)

# platform sources
if(LINUX)
	target_sources(PCSX2 PRIVATE
		${pcsx2LinuxSources}
		${pcsx2LinuxHeaders}
		)

	target_link_libraries(PCSX2_FLAGS INTERFACE
		PkgConfig::LIBUDEV
	)
endif()

if(WIN32)
	target_sources(PCSX2 PRIVATE
		${pcsx2WindowsSources}
	)
endif()

target_sources(PCSX2 PRIVATE ${pcsx2USBSources} ${pcsx2USBHeaders})

if(APPLE OR BSD)
	# Disc sources use IOKit, which exists on neither iOS nor tvOS.
	if(ARMSX2_IOS)
		# No disc support there; Apple/AppleEmbeddedStubs.cpp answers for what
		# CDVDdiscReader names.
	elseif(APPLE)
		target_sources(PCSX2 PRIVATE
			${pcsx2OSXSources})
	else()
		target_sources(PCSX2 PRIVATE
			${pcsx2FreeBSDSources})
	endif()
	target_sources(PCSX2 PRIVATE
		${pcsx2LinuxHeaders})
endif()

target_link_libraries(PCSX2_FLAGS INTERFACE
	common
	imgui
	fmt::fmt
	libchdr
	libzip::zip
	cpuinfo
	cubeb
	rcheevos
	discord-rpc
	simpleini
	freesurround
	Freetype::Freetype
	SDL3::SDL3
	ZLIB::ZLIB
	LZ4::LZ4
	SoundTouch::SoundTouch
	JPEG::JPEG
	PNG::PNG
	LZMA::LZMA
	Zstd::Zstd
	demanglegnu
	ccc
	plutovg::plutovg
	plutosvg::plutosvg
	${LIBC_LIBRARIES}
)

if(WIN32)
	target_link_libraries(PCSX2_FLAGS INTERFACE
		WIL::WIL
		WinPixEventRuntime::WinPixEventRuntime
		D3D12MemAlloc
		setupapi.lib
		ws2_32.lib
		shlwapi.lib
		iphlpapi.lib
		dsound.lib
		dxguid.lib
		dinput8.lib
		hid.lib
		PowrProf.lib
		d3dcompiler.lib
		dxcompiler.lib
		d3d11.lib
		d3d12.lib
		dxgi.lib
		strmiids.lib
		opengl32.lib
		comsuppw.lib
		dwmapi.lib
		OneCore.lib
	)
elseif(NOT ANDROID AND NOT IOS)
	# Android and iOS have no system libpcap; DEV9 uses Android/AndroidPcapStubs.cpp
	# instead, so they must NOT link PCAP::PCAP. iOS additionally skips
	# find_package(PCAP) (SearchForStuff.cmake), so the PCAP::PCAP target doesn't
	# exist and linking it fails at configure time (a bare else() here caught both
	# and broke them).
	target_link_libraries(PCSX2_FLAGS INTERFACE
		PCAP::PCAP
	)
endif()

# additonal include directories
if(ARCH_X86)
	target_include_directories(PCSX2_FLAGS INTERFACE "${CMAKE_SOURCE_DIR}/3rdparty/xbyak")
	target_compile_definitions(PCSX2_FLAGS INTERFACE XBYAK_NO_EXCEPTION)
endif()
target_include_directories(PCSX2_FLAGS INTERFACE
	"${CMAKE_CURRENT_SOURCE_DIR}"
	"${CMAKE_BINARY_DIR}/pcsx2"
	"${CMAKE_BINARY_DIR}/common/include"
)

set_source_files_properties(PrecompiledHeader.cpp PROPERTIES HEADER_FILE_ONLY TRUE)

# VUops.cpp (VU interp) and FPU.cpp (EE COP1 interp) must produce bit-exact
# results matching PS2 hardware, which does not fuse. The project-wide
# -ffp-contract=fast contracts `acc + fs * ft` into a single-rounded fmadd
# where the recompilers emit two roundings, so every contraction diverges from
# both the JIT and the console. The SCPH-90000 capture that settles which one
# the console does, and the count of fused instructions this line removes from
# VUops.cpp, are at the head of vu_madd_contract_console_tests.cpp.
#
# Not an aarch64-only hazard, so this line is not an ARCH_ARM64 candidate:
# -march=native supplies FMA on any host that has it, and the default
# non-multi-ISA build takes it (cmake/BuildParameters.cmake,
# DISABLE_ADVANCE_SIMD=OFF) -- upstream's own amd64 dev build contracts
# FPU.cpp's MADDA_S. Only multi-ISA (-msse4.1) and MSVC's x64 default arch
# lack the instruction, hence the NOT MSVC guard.
#
# FPU.cpp has no fusion sites left: its COP1 arithmetic no longer runs through
# host floats (eeMulAccumulate and friends). It stays on the list to keep that
# true.
#
# The recompilers call the float model in these two files mid-block and spill
# only the vector registers each function is declared to reach
# (EeFpuModelCall-arm64.h), none at all for the multiply. clang 22's SLP
# vectoriser turns the integer code of eeMulArray into q0-q5 and overwrites the
# caller's live floats. -mno-implicit-float keeps vector registers out of code
# that does not ask for them. It is an attribute on each function, so it holds
# in the LTO link, where -fno-slp-vectorize is forgotten.
if(NOT MSVC)
	set_source_files_properties(VUops.cpp FPU.cpp PROPERTIES COMPILE_OPTIONS "-ffp-contract=off;-mno-implicit-float")
endif()
if(ARMSX2_LINUX_PGO_FLAG)
	# Clang vectorizes the two counters in the divide loop with q0 and q1.
	# The JIT keeps both live across this call.
	set_property(SOURCE arm64/FPU-divunit-arm64.cpp APPEND PROPERTY COMPILE_OPTIONS -mno-implicit-float)
	# Keep eeBoothPartial's switch visible to the model register check.
	set_property(SOURCE FPU.cpp APPEND PROPERTY COMPILE_OPTIONS -fno-jump-tables)
endif()

# The RAISR upscaler's scalar and NEON paths must round identically, so the only fused
# multiply-adds are the ones it writes out (MulAdd / vfmaq). GSTextureUpscaler.cpp says so with a
# pragma on clang; this covers GCC.
if(NOT MSVC)
	set_source_files_properties(GS/Renderers/HW/GSTextureUpscaler.cpp PROPERTIES COMPILE_OPTIONS "-ffp-contract=off")
endif()

# The VU1 loops written by hand give microVU's results, and microVU rounds the product and the sum
# of a multiply-add separately.
if(NOT MSVC)
	set_source_files_properties(arm64/vuaot/VuAotKernels.cpp PROPERTIES COMPILE_OPTIONS "-ffp-contract=off")
endif()
if(COMMAND target_precompile_headers)
	message("Using precompiled headers.")
	target_precompile_headers(PCSX2_FLAGS INTERFACE PrecompiledHeader.h)
endif()

# Copy resource files if needed
function(pcsx2_resource target path basedir)
	get_filename_component(dir ${path} DIRECTORY)
	file(RELATIVE_PATH subdir ${basedir} ${dir})
	if(APPLE)
		target_sources(${target} PRIVATE ${path})
		set_source_files_properties(${path} PROPERTIES MACOSX_PACKAGE_LOCATION Resources/${subdir})
	else()
		add_custom_command(TARGET ${target} POST_BUILD
			COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:${target}>/resources/${subdir}"
			COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${path}" "$<TARGET_FILE_DIR:${target}>/resources/${subdir}")
	endif()
	source_group(Resources/${subdir} FILES ${path})
endfunction()

# Copy the bin/resources tree (and, off-Windows, bin/docs) next to a built
# executable so it can find them at runtime via AppRoot/resources. Shared by
# every user-facing frontend (pcsx2-qt, pcsx2-sdl) so they stay in lockstep.
function(pcsx2_copy_runtime_resources target)
	file(GLOB_RECURSE RESOURCE_FILES ${CMAKE_SOURCE_DIR}/bin/resources/*)
	foreach(path IN LISTS RESOURCE_FILES)
		get_filename_component(file ${path} NAME)
		if("${file}" MATCHES "^\\.") # Don't copy macOS garbage (mainly Finder's .DS_Store files) into application
			continue()
		endif()
		if (NOT WIN32 AND "${path}" MATCHES "/dx11/") # Don't include unnecessary stuff
			continue()
		endif()
		if (NOT BUNDLE_EMOJI_FONT AND "${path}" MATCHES "fonts/Twemoji")
			continue()
		endif()
		pcsx2_resource(${target} ${path} ${CMAKE_SOURCE_DIR}/bin/resources/)
	endforeach()

	# Mobile-GPU GameDB overlay (ARM64 Linux handheld tilers). It lives OUTSIDE
	# bin/resources/ so the GLOB above never ships it on a desktop GPU; copy it in
	# only when explicitly enabled. It lands flat as resources/armsx2_overrides.yaml,
	# where the GameDatabase override loader finds it (and silently skips it when
	# it's not present, i.e. everywhere the option is off).
	if(ENABLE_MOBILE_GAMEDB_OVERLAY)
		pcsx2_resource(${target}
			${CMAKE_SOURCE_DIR}/bin/resources-overlay/armsx2_overrides.yaml
			${CMAKE_SOURCE_DIR}/bin/resources-overlay/)
	endif()

	# Add docs to resources for not-Windows, since they don't use the bin directory.
	if(NOT WIN32)
		file(GLOB_RECURSE DOCS_FILES ${CMAKE_SOURCE_DIR}/bin/docs/*)
		foreach(path IN LISTS DOCS_FILES)
			get_filename_component(file ${path} NAME)
			if("${file}" MATCHES "^\\.") # Don't copy macOS garbage (mainly Finder's .DS_Store files) into application
				continue()
			endif()
			pcsx2_resource(${target} ${path} ${CMAKE_SOURCE_DIR}/bin/)
		endforeach()
	endif()
endfunction()

if (NOT APPLE)
	set_target_properties(PCSX2 PROPERTIES
		OUTPUT_NAME pcsx2
	)
endif()

fixup_file_properties(PCSX2)
# Directories like /usr/local/include, /opt/local/include, etc tend to include lots of headers from lots of libraries.
# Possibly including libraries that we compiled versions of with the dependency build script.
# To ensure the dependency build script's headers are preferred, push any directories that look like */local/include to the end.
force_include_last(PCSX2_FLAGS "/(usr|local)/include/?$")

if (APPLE)
	if(NOT ARMSX2_IOS)
		# AppKit and IOKit are macOS-only.
		find_library(APPKIT_LIBRARY AppKit)
		find_library(IOKIT_LIBRARY IOKit)
		find_library(METAL_LIBRARY Metal)
		find_library(QUARTZCORE_LIBRARY QuartzCore)
		find_library(AVFOUNDATION_LIBRARY AVFoundation)
		find_library(COREMEDIA_LIBRARY CoreMedia)
		target_link_libraries(PCSX2_FLAGS INTERFACE
			${APPKIT_LIBRARY}
			${IOKIT_LIBRARY}
			${METAL_LIBRARY}
			${QUARTZCORE_LIBRARY}
			${AVFOUNDATION_LIBRARY}
			${COREMEDIA_LIBRARY}
		)
	elseif(ENABLE_LIBRETRO)
		# The iOS app links these at its own target, so PCSX2 never had to -
		# but a libretro core is the final link itself, and the Metal renderer
		# it carries names MTLCreateSystemDefaultDevice and CAMetalLayer. The
		# two macOS-only frameworks above stay out.
		find_library(METAL_LIBRARY Metal)
		find_library(QUARTZCORE_LIBRARY QuartzCore)
		find_library(AVFOUNDATION_LIBRARY AVFoundation)
		find_library(COREMEDIA_LIBRARY CoreMedia)
		target_link_libraries(PCSX2_FLAGS INTERFACE
			${METAL_LIBRARY}
			${QUARTZCORE_LIBRARY}
			${AVFOUNDATION_LIBRARY}
			${COREMEDIA_LIBRARY}
		)
	endif()
	# Weak-link MetalFX so older OS versions still load. Skip it where the SDK
	# does not carry the framework at all - the iOS simulator and tvOS (see
	# PCSX2_HAS_METALFX in GSDeviceMTL.h) - because linking it there fails with
	# "framework not found".
	#
	# ARMSX2_REAL_DEVICE is the iOS app's own switch and nothing sets it for the
	# libretro core, which is only ever built against a device SDK, or for Mac
	# Catalyst - and without the framework the link is short
	# MTLFXSpatialScalerDescriptor, because the header is there and
	# PCSX2_HAS_METALFX is 1.
	if(NOT CMAKE_SYSTEM_NAME STREQUAL "tvOS"
	   AND (ARMSX2_REAL_DEVICE OR ARMSX2_MAC_CATALYST OR ENABLE_LIBRETRO
	        OR NOT CMAKE_SYSTEM_NAME STREQUAL "iOS"))
		target_link_options(PCSX2_FLAGS INTERFACE "SHELL:-weak_framework MetalFX")
	endif()
endif()

set_property(GLOBAL PROPERTY PCSX2_SOURCE_DIR ${CMAKE_CURRENT_SOURCE_DIR})
set_property(GLOBAL PROPERTY PCSX2_METAL_SHADERS ${pcsx2GSMetalShaders})

function(setup_main_executable target)
	pcsx2_copy_runtime_resources(${target})

	get_property(PCSX2_SOURCE_DIR GLOBAL PROPERTY PCSX2_SOURCE_DIR)
	get_property(PCSX2_METAL_SHADERS GLOBAL PROPERTY PCSX2_METAL_SHADERS)

	if(WIN32)
		target_sources(${target} PRIVATE
			${PCSX2_SOURCE_DIR}/windows/PCSX2.manifest
			${PCSX2_SOURCE_DIR}/windows/PCSX2.rc
		)
		set_target_properties(${target} PROPERTIES WIN32_EXECUTABLE TRUE)
		install(TARGETS ${target} DESTINATION ${CMAKE_SOURCE_DIR}/bin)
		if(MSVC)
			install(FILES $<TARGET_PDB_FILE:${target}> DESTINATION ${CMAKE_SOURCE_DIR}/bin)
		endif()

		# Copy dependency libraries. Bundle the DLLs from the dependency prefix we
		# actually built against -- deps/bin for the x64 build, deps-arm64/bin for
		# the native arm64 build -- rather than assuming a fixed path, so we never
		# ship wrong-arch DLLs. Fall back to deps/bin when no prefix was supplied.
		# Normalize to forward slashes: CMAKE_PREFIX_PATH may arrive with native
		# backslashes (e.g. %cd%\deps-arm64 from the Windows workflow), and a
		# backslash path baked into the generated cmake_install.cmake string trips
		# "Invalid character escape" (\a, \b, ...) at install time.
		file(TO_CMAKE_PATH "${CMAKE_SOURCE_DIR}/deps/bin" DEPS_BINDIR)
		foreach(_prefix IN LISTS CMAKE_PREFIX_PATH)
			file(TO_CMAKE_PATH "${_prefix}" _prefix)
			if(EXISTS "${_prefix}/bin")
				set(DEPS_BINDIR "${_prefix}/bin")
				break()
			endif()
		endforeach()
		set(DEPS_TO_COPY freetype.dll harfbuzz.dll jpeg62.dll libpng16.dll libsharpyuv.dll libwebp.dll libwebpdemux.dll libwebpmux.dll lz4.dll SDL3.dll shaderc_shared.dll z.dll zstd.dll plutovg.dll plutosvg.dll ryml.dll dxcompiler.dll)
		set(DEPS_TO_COPY
			$<IF:$<CONFIG:Debug>,kddockwidgets-qt6d.dll,kddockwidgets-qt6.dll>
			${DEPS_TO_COPY}
		)
		foreach(DEP_TO_COPY ${DEPS_TO_COPY})
			install(FILES "${DEPS_BINDIR}/${DEP_TO_COPY}" DESTINATION "${CMAKE_SOURCE_DIR}/bin")
		endforeach()

		file(GLOB OPT_DEPS_FULL_PATHS
			"${DEPS_BINDIR}/avcodec-*.dll"
			"${DEPS_BINDIR}/avformat-*.dll"
			"${DEPS_BINDIR}/avutil-*.dll"
			"${DEPS_BINDIR}/swscale-*.dll"
			"${DEPS_BINDIR}/swresample-*.dll"
		)
		install(FILES ${OPT_DEPS_FULL_PATHS} DESTINATION "${CMAKE_SOURCE_DIR}/bin" OPTIONAL)

		set(OPT_DEPS_TO_COPY ${OPT_DEPS_FULL_PATHS})
		list(TRANSFORM OPT_DEPS_TO_COPY REPLACE "^.*/" "")

		set(SYMBOLS_TO_COPY ${DEPS_TO_COPY} ${OPT_DEPS_TO_COPY})
		list(TRANSFORM SYMBOLS_TO_COPY REPLACE "[.]dll" ".pdb")
		foreach(SYMBOL_TO_COPY ${SYMBOLS_TO_COPY})
			install(FILES "${DEPS_BINDIR}/${SYMBOL_TO_COPY}" DESTINATION "${CMAKE_SOURCE_DIR}/bin" OPTIONAL)
		endforeach()

		set(AGILITY_DEPS_TO_COPY D3D12Core.dll d3d12SDKLayers.dll)
		foreach(AGILITY_DEP_TO_COPY ${AGILITY_DEPS_TO_COPY})
			install(FILES "${DEPS_BINDIR}/D3D12/${AGILITY_DEP_TO_COPY}" DESTINATION "${CMAKE_SOURCE_DIR}/bin/D3D12" OPTIONAL)
		endforeach()

		get_target_property(WINDEPLOYQT_EXE Qt6::windeployqt IMPORTED_LOCATION)
		install(CODE "execute_process(COMMAND \"${WINDEPLOYQT_EXE}\" \"${CMAKE_SOURCE_DIR}/bin/$<TARGET_FILE_NAME:${target}>\" --plugindir \"${CMAKE_SOURCE_DIR}/bin/QtPlugins\" --pdb --no-compiler-runtime --no-system-d3d-compiler --no-system-dxc-compiler --no-translations --no-network COMMAND_ERROR_IS_FATAL ANY)")
		install(CODE "file(WRITE \"${CMAKE_SOURCE_DIR}/bin/qt.conf\" \"[Paths]\\nPlugins = ./QtPlugins\")")
	endif()


	if (UNIX AND NOT APPLE)
		if (PACKAGE_MODE)
			install(TARGETS pcsx2-qt DESTINATION ${CMAKE_INSTALL_FULL_BINDIR})
			install(DIRECTORY ${CMAKE_SOURCE_DIR}/bin/resources DESTINATION ${CMAKE_INSTALL_FULL_DATADIR}/PCSX2)
			install(DIRECTORY ${CMAKE_BINARY_DIR}/bin/translations DESTINATION ${CMAKE_INSTALL_FULL_DATADIR}/PCSX2)
		else()
			install(TARGETS pcsx2-qt DESTINATION ${CMAKE_SOURCE_DIR}/bin)
		endif()
	endif()

	if(APPLE)
		if(CMAKE_GENERATOR MATCHES "Xcode")
			# If we're generating an xcode project, you can just add the shaders to the main pcsx2 target and xcode will deal with them properly
			# This will make sure xcode supplies code completion, etc (if you use a custom command, it won't)
			set_target_properties(${target} PROPERTIES
				XCODE_ATTRIBUTE_MTL_ENABLE_DEBUG_INFO INCLUDE_SOURCE
			)
			foreach(shader IN LISTS PCSX2_METAL_SHADERS)
				target_sources(${target} PRIVATE ${PCSX2_SOURCE_DIR}/${shader})
				set_source_files_properties(${PCSX2_SOURCE_DIR}/${shader} PROPERTIES LANGUAGE METAL)
			endforeach()
		else()
			function(generateMetallib std triple outputName)
				set(pcsx2GSMetalShaderOut)
				set(flags
					-ffast-math
					$<$<NOT:$<CONFIG:Release,MinSizeRel>>:-gline-tables-only>
					$<$<NOT:$<CONFIG:Release,MinSizeRel>>:-MO>
				)
				foreach(shader IN LISTS PCSX2_METAL_SHADERS)
					set(shaderOut ${CMAKE_CURRENT_BINARY_DIR}/${outputName}/${shader}.air)
					list(APPEND pcsx2GSMetalShaderOut ${shaderOut})
					get_filename_component(shaderDir ${shaderOut} DIRECTORY)
					add_custom_command(OUTPUT ${shaderOut}
						COMMAND ${CMAKE_COMMAND} -E make_directory ${shaderDir}
						COMMAND xcrun metal ${flags} -std=${std} -target ${triple} -o ${shaderOut} -c ${PCSX2_SOURCE_DIR}/${shader}
						DEPENDS ${PCSX2_SOURCE_DIR}/${shader} ${PCSX2_SOURCE_DIR}/GS/Renderers/Metal/GSMTLSharedHeader.h ${PCSX2_SOURCE_DIR}/GS/Renderers/Metal/GSMTLShaderCommon.h
					)
					set(metallib ${CMAKE_CURRENT_BINARY_DIR}/${outputName}.metallib)
				endforeach()
				add_custom_command(OUTPUT ${metallib}
					COMMAND xcrun metallib -o ${metallib} ${pcsx2GSMetalShaderOut}
					DEPENDS ${pcsx2GSMetalShaderOut}
				)
				pcsx2_resource(${target} ${metallib} ${CMAKE_CURRENT_BINARY_DIR})
			endfunction()
			generateMetallib(macos-metal2.0 air64-apple-macos10.13 default)
			generateMetallib(macos-metal2.2 air64-apple-macos10.15 Metal22)
			generateMetallib(macos-metal2.3 air64-apple-macos11.0  Metal23)
		endif()

		set_target_properties(${target} PROPERTIES
			MACOSX_BUNDLE true
			MACOSX_BUNDLE_INFO_PLIST "${PCSX2_SOURCE_DIR}/Resources/Info.plist.in"
			XCODE_ATTRIBUTE_CODE_SIGN_ENTITLEMENTS "${PCSX2_SOURCE_DIR}/Resources/PCSX2.entitlements"
			OUTPUT_NAME ARMSX2
			# Fixes complaints when Xcode tries to sign for running locally about MoltenVK not being signed
			XCODE_ATTRIBUTE_OTHER_CODE_SIGN_FLAGS --deep
		)

		pcsx2_resource(${target} ${PCSX2_SOURCE_DIR}/Resources/ARMSX2.icns ${PCSX2_SOURCE_DIR}/Resources)

		# Copy shaderc into the bundle
		target_sources(${target} PRIVATE "${SHADERC_LIBRARY}")
		set_source_files_properties("${SHADERC_LIBRARY}" PROPERTIES MACOSX_PACKAGE_LOCATION Frameworks)

		# Copy MoltenVK into the bundle
		unset(MOLTENVK_PATH CACHE)
		find_file(MOLTENVK_PATH NAMES
			libMoltenVK.dylib
			lib/libMoltenVK.dylib
		)
		if (MOLTENVK_PATH)
			target_sources(${target} PRIVATE "${MOLTENVK_PATH}")
			set_source_files_properties("${MOLTENVK_PATH}" PROPERTIES MACOSX_PACKAGE_LOCATION Frameworks)
			message(STATUS "Using MoltenVK from ${MOLTENVK_PATH}")
		else()
			message(WARNING "MoltenVK not found in path, it will depend on the target system having it.")
		endif()

		# If they say to skip postprocess bundle, leave the target in but make it so they have
		# to manually run it
		if (SKIP_POSTPROCESS_BUNDLE)
			set(postprocessBundleType "")
		else()
			set(postprocessBundleType ALL)
		endif()

		add_custom_target(pcsx2-postprocess-bundle ${postprocessBundleType}
			COMMAND Qt6::macdeployqt "$<TARGET_FILE_DIR:${target}>/../.." -no-strip
		)
		add_dependencies(pcsx2-postprocess-bundle ${target})
	endif()

	if(ENABLE_SETCAP AND UNIX AND NOT APPLE)
		message(WARNING "Networking capabilities enabled on the main executable, building will require temporary root elevation.")
		message(WARNING "File capabilities can disable LD_PRELOAD-based integrations such as the Steam overlay and Steam Input.")
		add_custom_target(
			pcsx2-enable-setcap
			ALL
			DEPENDS ${target}
			COMMAND bash -c "set +x\; echo 'Elevating to enable networking capability on $<TARGET_FILE:${target}>...'\; sudo setcap 'CAP_NET_RAW+eip CAP_NET_ADMIN+eip' '$<TARGET_FILE:${target}>'"
		)
	endif()

	if(PCSX2_EXE_NAME)
		set_target_properties(${target} PROPERTIES OUTPUT_NAME ${PCSX2_EXE_NAME})
	endif()
endfunction()

source_groups_from_vcxproj_filters(pcsx2.vcxproj.filters)

# Unix-only files aren't in the vcxproj.filters
source_group(System/Ps2/DEV9 REGULAR_EXPRESSION DEV9/*)
source_group(System/Ps2/PAD FILES ${pcsx2PADSources} ${pcsx2PADHeaders})
source_group(System/Ps2/SPU2 REGULAR_EXPRESSION SPU2/*)
source_group(System/Ps2/USB REGULAR_EXPRESSION USB/*)
source_group(System/Ps2/GS/Renderers/Metal REGULAR_EXPRESSION GS/Renderers/Metal/*)

# Generated resource files
source_group(Resources/GUI FILES ${pcsx2GuiResources})
source_group(Resources/PAD FILES ${pcsx2PADResources})
source_group(Resources/Recording FILES ${pcsx2RecordingVirtualPadResources})
source_group(Resources REGULAR_EXPRESSION ${CMAKE_CURRENT_BINARY_DIR}/*)

# The sources that use the profile. A new or renamed interpreter file has to be added here.
if(PCSX2_PGO_PROFILE)
	get_target_property(pcsx2PgoSources PCSX2 SOURCES)
	list(FILTER pcsx2PgoSources INCLUDE REGEX "(^|/)(no-jit-improvements|VuCachedInterp|R3000A[A-Za-z0-9_]*|Interpreter|R5900IssueModel|R5900|R5900OpcodeImpl|FPU|MMI|COP0|COP2|VU[A-Za-z0-9_]*|MTVU|Iop(Counters|Dma|Bios|Mem|HwRead|HwWrite|Irq)|Counters|Vif[A-Za-z0-9_]*|Gif[A-Za-z0-9_]*|vtlb|Memory|Dmac|Hw[A-Za-z0-9_]*|Sif[A-Za-z0-9_]*|sif[A-Za-z0-9_]*|SPU2/[A-Za-z0-9_]+)\\.cpp$")
	set_property(SOURCE ${pcsx2PgoSources} TARGET_DIRECTORY PCSX2 APPEND PROPERTY COMPILE_OPTIONS ${PCSX2_PGO_USE_OPTIONS})
endif()

if(ANDROID OR ENABLE_TESTS)
	add_subdirectory(GamePanels)
endif()
