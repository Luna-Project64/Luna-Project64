cmake_minimum_required(VERSION 3.24)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

set(CMAKE_C_COMPILER "clang" CACHE STRING "C compiler" FORCE)
set(CMAKE_CXX_COMPILER "clang++" CACHE STRING "C++ compiler" FORCE)

# set (CMAKE_C_FLAGS "" CACHE STRING "C flags" FORCE)
# set (CMAKE_CXX_FLAGS "" CACHE STRING "C++ flags" FORCE)

project(Project64 LANGUAGES C CXX)

set(CMAKE_C_STANDARD 17)

set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})

set(CMAKE_BUILD_RPATH_USE_ORIGIN ON)
set(CMAKE_INSTALL_RPATH "$ORIGIN/rt")
set(CMAKE_BUILD_RPATH "$ORIGIN/rt")

find_package(OpenSSL 3.0 REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(DBUS REQUIRED IMPORTED_TARGET dbus-1)

# Optional: keep the source tree clean by using an out-of-source build.
if("${CMAKE_SOURCE_DIR}" STREQUAL "${CMAKE_BINARY_DIR}")
    message(WARNING "In-source build detected. It is recommended to build in a separate directory.")
endif()

add_compile_options(
    -mssse3
    -fms-extensions
    -fdelayed-template-parsing
    -Wno-incompatible-pointer-types
    -ggdb
    -ivfsoverlay ${CMAKE_SOURCE_DIR}/dows-release/win.yaml
    -I/dows
    # The reason why memcpy with fsrm was added is to try to avoid cases
    # when libc will decide to change its 'memcpy' implementation which is needed for mem filter.
    # Currently I do support AVX2 vector copy support but it is better to be more robust.
    "SHELL:-Xclang -target-feature -Xclang +fsrm"
    "SHELL:-mllvm -x86-use-fsrm-for-memcpy"
#    -fsanitize=address
)
#add_link_options(-fsanitize=address)

include_directories(SYSTEM dows-release/include dows-release/idl dows-release/include/atl ../Source ../Source/Project64-core ../RAInterface)
include_directories(../Source/3rdParty/zlib ../Source/3rdParty ../Source/Project64)

find_package(PNG REQUIRED)

add_compile_definitions(DOWS __WINESRC__ WINE_UNICODE_NATIVE WINE_UNIX_LIB _M_X64 _WCHAR_T_DEFINED _WCTYPE_T_DEFINED _ATL_NO_DOCHOSTUIHANDLER)
add_compile_definitions(WINVER=0x0600 _WIN32_WINNT=0x0600 _WIN32_IE=0x0600 _RICHEDIT_VER=0x0300)
add_compile_definitions(X86_FEATURES X86_SSE2 X86_SSSE3 X86_SSE42 HAVE_BUILTIN_CTZ HAVE_ZLIB WITH_GZFILEOP HAVE_ATTRIBUTE_ALIGNED HAVE_WZAES _LARGEFILE64_SOURCE DISTORM_LIGHT RETROACHIEVEMENTS)

# TODO: enable LTO for Release when ready.
# add_compile_options($<$<CONFIG:Release>:-flto=thin>)

add_library(luna SHARED
    ../Source/3rdParty/7zip/7zAlloc.c
    ../Source/3rdParty/7zip/7zBuf.c
    ../Source/3rdParty/7zip/7zBuf2.c
    ../Source/3rdParty/7zip/7zCrc.c
    ../Source/3rdParty/7zip/7zCrcOpt.c
    ../Source/3rdParty/7zip/7zDec.c
    ../Source/3rdParty/7zip/7zFile.c
    ../Source/3rdParty/7zip/7zIn.c
    ../Source/3rdParty/7zip/7zStream.c
    ../Source/3rdParty/7zip/Alloc.c
    ../Source/3rdParty/7zip/Bcj2.c
    ../Source/3rdParty/7zip/Bra.c
    ../Source/3rdParty/7zip/Bra86.c
    ../Source/3rdParty/7zip/BraIA64.c
    ../Source/3rdParty/7zip/CpuArch.c
    ../Source/3rdParty/7zip/Delta.c
    ../Source/3rdParty/7zip/LzFind.c
    ../Source/3rdParty/7zip/LzFindMt.c
    ../Source/3rdParty/7zip/Lzma2Dec.c
    ../Source/3rdParty/7zip/Lzma2Enc.c
    ../Source/3rdParty/7zip/Lzma86Dec.c
    ../Source/3rdParty/7zip/Lzma86Enc.c
    ../Source/3rdParty/7zip/LzmaDec.c
    ../Source/3rdParty/7zip/LzmaEnc.c
    ../Source/3rdParty/7zip/LzmaLib.c
    ../Source/3rdParty/7zip/MtCoder.c
    ../Source/3rdParty/7zip/Ppmd7.c
    ../Source/3rdParty/7zip/Ppmd7Dec.c
    ../Source/3rdParty/7zip/Ppmd7Enc.c
    ../Source/3rdParty/7zip/Sha256.c
    ../Source/3rdParty/7zip/Threads.c
    ../Source/3rdParty/7zip/Xz.c
    ../Source/3rdParty/7zip/XzCrc64.c
    ../Source/3rdParty/7zip/XzDec.c
    ../Source/3rdParty/7zip/XzEnc.c
    ../Source/3rdParty/7zip/XzIn.c
    ../Source/3rdParty/discord-rpc/connection_unix.cpp
    ../Source/3rdParty/discord-rpc/discord_register_linux.cpp
    ../Source/3rdParty/discord-rpc/discord_rpc.cpp
    ../Source/3rdParty/discord-rpc/rpc_connection.cpp
    ../Source/3rdParty/discord-rpc/serialization.cpp
    ../Source/3rdParty/distorm/instructions.c
    ../Source/3rdParty/distorm/decoder.c
    ../Source/3rdParty/distorm/distorm.c
    ../Source/3rdParty/distorm/insts.c
    ../Source/3rdParty/distorm/operands.c
    ../Source/3rdParty/distorm/prefix.c
    ../Source/3rdParty/distorm/textdefs.c
    ../Source/3rdParty/duktape/duktape.c
    ../Source/3rdParty/zlib/adler32.c
    ../Source/3rdParty/zlib/arch/generic/adler32_c.c
    ../Source/3rdParty/zlib/arch/generic/adler32_fold_c.c
    ../Source/3rdParty/zlib/arch/generic/chunkset_c.c
    ../Source/3rdParty/zlib/arch/generic/compare256_c.c
    ../Source/3rdParty/zlib/arch/generic/crc32_braid_c.c
    ../Source/3rdParty/zlib/arch/generic/crc32_fold_c.c
    ../Source/3rdParty/zlib/arch/generic/slide_hash_c.c
    ../Source/3rdParty/zlib/arch/x86/adler32_sse42.c
    ../Source/3rdParty/zlib/arch/x86/adler32_ssse3.c
    ../Source/3rdParty/zlib/arch/x86/chunkset_sse2.c
    ../Source/3rdParty/zlib/arch/x86/chunkset_ssse3.c
    ../Source/3rdParty/zlib/arch/x86/compare256_sse2.c
    ../Source/3rdParty/zlib/arch/x86/slide_hash_sse2.c
    ../Source/3rdParty/zlib/arch/x86/x86_features.c
    ../Source/3rdParty/zlib/compress.c
    ../Source/3rdParty/zlib/cpu_features.c
    ../Source/3rdParty/zlib/crc32.c
    ../Source/3rdParty/zlib/crc32_braid_comb.c
    ../Source/3rdParty/zlib/deflate.c
    ../Source/3rdParty/zlib/deflate_fast.c
    ../Source/3rdParty/zlib/deflate_huff.c
    ../Source/3rdParty/zlib/deflate_medium.c
    ../Source/3rdParty/zlib/deflate_quick.c
    ../Source/3rdParty/zlib/deflate_rle.c
    ../Source/3rdParty/zlib/deflate_slow.c
    ../Source/3rdParty/zlib/deflate_stored.c
    ../Source/3rdParty/zlib/functable.c
    ../Source/3rdParty/zlib/gzlib.c
    ../Source/3rdParty/zlib/gzread.c
    ../Source/3rdParty/zlib/gzwrite.c
    ../Source/3rdParty/zlib/infback.c
    ../Source/3rdParty/zlib/inflate.c
    ../Source/3rdParty/zlib/inftrees.c
    ../Source/3rdParty/zlib/insert_string.c
    ../Source/3rdParty/zlib/insert_string_roll.c
    ../Source/3rdParty/zlib/contrib/minizip/mz_compat.c
    ../Source/3rdParty/zlib/contrib/minizip/mz_crypt.c
    ../Source/3rdParty/zlib/contrib/minizip/mz_crypt_openssl.c
    #../Source/3rdParty/zlib/contrib/minizip/mz_crypt_winxp.c
    ../Source/3rdParty/zlib/contrib/minizip/mz_os.c
    ../Source/3rdParty/zlib/contrib/minizip/mz_os_win32.c
    ../Source/3rdParty/zlib/contrib/minizip/mz_strm.c
    ../Source/3rdParty/zlib/contrib/minizip/mz_strm_buf.c
    ../Source/3rdParty/zlib/contrib/minizip/mz_strm_mem.c
    ../Source/3rdParty/zlib/contrib/minizip/mz_strm_os_win32.c
    ../Source/3rdParty/zlib/contrib/minizip/mz_strm_pkcrypt.c
    ../Source/3rdParty/zlib/contrib/minizip/mz_strm_split.c
    ../Source/3rdParty/zlib/contrib/minizip/mz_strm_wzaes.c
    ../Source/3rdParty/zlib/contrib/minizip/mz_strm_zlib.c
    ../Source/3rdParty/zlib/contrib/minizip/mz_zip.c
    ../Source/3rdParty/zlib/contrib/minizip/mz_zip_rw.c
    ../Source/3rdParty/zlib/trees.c
    ../Source/3rdParty/zlib/uncompr.c
    ../Source/3rdParty/zlib/zutil.c
    ../Source/Common/WinEscape.cpp
    ../Source/Common/CriticalSection.cpp
    ../Source/Common/DateTime.cpp
    ../Source/Common/DynamicLibrary.cpp
    ../Source/Common/File.cpp
    ../Source/Common/HighResTimeStamp.cpp
    ../Source/Common/IniFile.cpp
    ../Source/Common/Log.cpp
    ../Source/Common/md5.cpp
    ../Source/Common/MemoryManagement.cpp
    ../Source/Common/MemTest.cpp
    ../Source/Common/path.cpp
    ../Source/Common/Platform.cpp
    ../Source/Common/Random.cpp
    ../Source/Common/SipHash.cpp
    ../Source/Common/StdString.cpp
    ../Source/Common/StrKit.cpp
    ../Source/Common/SyncEvent.cpp
    ../Source/Common/Thread.cpp
    ../Source/Common/Trace.cpp
    ../Source/Common/Util.cpp
    ../Source/Project64/diskio.cpp
    ../Source/Project64/ff.cpp
    ../Source/Project64/ffunicode.cpp
    ../Source/Project64/GitHubUpdater.cpp
    ../Source/Project64/DarkMode.cpp
    ../Source/Project64/DarkModeUtils.cpp
    ../Source/Project64/ProfileManager.cpp
    ../Source/Project64/UserInterface/About.cpp
    ../Source/Project64/UserInterface/Debugger/CPULog.cpp
    ../Source/Project64/UserInterface/Debugger/Debugger-CPULogView.cpp
    ../Source/Project64/main.cpp
    ../Source/Project64/Plugins/PluginList.cpp
    ../Source/Project64/Settings/GuiSettings.cpp
    ../Source/Project64/Settings/NotificationSettings.cpp
    ../Source/Project64/Settings/UISettings.cpp
    ../Source/Project64/UserInterface/CheatUI.cpp
    ../Source/Project64/UserInterface/Debugger/Assembler.cpp
    ../Source/Project64/UserInterface/Debugger/Breakpoints.cpp
    ../Source/Project64/UserInterface/Debugger/Debugger-AddBreakpoint.cpp
    ../Source/Project64/UserInterface/Debugger/Debugger-AddSymbol.cpp
    ../Source/Project64/UserInterface/Debugger/Debugger-Commands.cpp
    ../Source/Project64/UserInterface/Debugger/Debugger-DMALogView.cpp
    ../Source/Project64/UserInterface/Debugger/Debugger-ExceptionBreakpoints.cpp
    ../Source/Project64/UserInterface/Debugger/Debugger-MemoryDump.cpp
    ../Source/Project64/UserInterface/Debugger/Debugger-MemorySearch.cpp
    ../Source/Project64/UserInterface/Debugger/Debugger-RegisterTabs.cpp
    ../Source/Project64/UserInterface/Debugger/Debugger-Scripts.cpp
    ../Source/Project64/UserInterface/Debugger/Debugger-StackTrace.cpp
    ../Source/Project64/UserInterface/Debugger/Debugger-StackView.cpp
    ../Source/Project64/UserInterface/Debugger/Debugger-Symbols.cpp
    ../Source/Project64/UserInterface/Debugger/Debugger-TLB.cpp
    ../Source/Project64/UserInterface/Debugger/Debugger-ViewMemory.cpp
    ../Source/Project64/UserInterface/Debugger/Debugger.cpp
    ../Source/Project64/UserInterface/Debugger/DebugMMU.cpp
    ../Source/Project64/UserInterface/Debugger/DMALog.cpp
    ../Source/Project64/UserInterface/Debugger/MemoryScanner.cpp
    ../Source/Project64/UserInterface/Debugger/ScriptHook.cpp
    ../Source/Project64/UserInterface/Debugger/ScriptInstance.cpp
    ../Source/Project64/UserInterface/Debugger/ScriptInstanceIo_posix.cpp
    ../Source/Project64/UserInterface/Debugger/ScriptSystem.cpp
    ../Source/Project64/UserInterface/Debugger/Symbols.cpp
    ../Source/Project64/UserInterface/DiscordRPC.cpp
    ../Source/Project64/UserInterface/EnhancementUI.cpp
    ../Source/Project64/UserInterface/MainWindow.cpp
    ../Source/Project64/UserInterface/LoggingUI.cpp
    ../Source/Project64/UserInterface/MainMenu.cpp
    ../Source/Project64/UserInterface/MenuItem.cpp
    ../Source/Project64/UserInterface/MenuShortCuts.cpp
    ../Source/Project64/UserInterface/Notification.cpp
    ../Source/Project64/UserInterface/ProfilesConfigUI.cpp
    ../Source/Project64/UserInterface/ProjectSupport.cpp
    ../Source/Project64/UserInterface/RomBrowser.cpp
    ../Source/Project64/UserInterface/RomInformation.cpp
    ../Source/Project64/UserInterface/SdcardFsUI.cpp
    ../Source/Project64/UserInterface/SettingsConfig.cpp
    ../Source/Project64/UserInterface/Settings/SettingsPage-AdvancedOptions.cpp
    ../Source/Project64/UserInterface/Settings/SettingsPage-Defaults.cpp
    ../Source/Project64/UserInterface/Settings/SettingsPage-Directories.cpp
    ../Source/Project64/UserInterface/Settings/SettingsPage-DiskDrive.cpp
    ../Source/Project64/UserInterface/Settings/SettingsPage-Game-DiskDrive.cpp
    ../Source/Project64/UserInterface/Settings/SettingsPage-Game-General.cpp
    ../Source/Project64/UserInterface/Settings/SettingsPage-Game-Plugin.cpp
    ../Source/Project64/UserInterface/Settings/SettingsPage-Game-Recompiler.cpp
    ../Source/Project64/UserInterface/Settings/SettingsPage-Game-Status.cpp
    ../Source/Project64/UserInterface/Settings/SettingsPage-GameBrowser.cpp
    ../Source/Project64/UserInterface/Settings/SettingsPage-KeyboardShortcuts.cpp
    ../Source/Project64/UserInterface/Settings/SettingsPage-Options.cpp
    ../Source/Project64/UserInterface/Settings/SettingsPage-Plugin.cpp
    ../Source/Project64/UserInterface/Settings/SettingsPage.cpp
    ../Source/Project64/UserInterface/SupportEnterCode.cpp
    ../Source/Project64/UserInterface/SupportWindow.cpp
    ../Source/Project64/UserInterface/WelcomeScreen.cpp
    ../Source/Project64/UserInterface/WTLControls/EditNumber32.cpp
    ../Source/Project64/UserInterface/WTLControls/GetCWindowText.cpp
    ../Source/Project64/UserInterface/WTLControls/HexEditCtrl.cpp
    ../Source/Project64/UserInterface/WTLControls/ModifiedEditBox.cpp
    ../Source/Project64/UserInterface/WTLControls/PartialGroupBox.cpp
    ../Source/Project64/UserInterface/WTLControls/wtl-BitmapPicture.cpp
    ../Source/Project64-core/GDBServer.cpp
    ../Source/Project64-core/MemoryState.cpp
    ../Source/Project64-core/Minidump.cpp
    ../Source/Project64-core/RetroAchievements.cpp
    ../Source/Project64-core/AppInit.cpp
    ../Source/Project64-core/InputDelayer.cpp
    ../Source/Project64-core/Logging.cpp
    ../Source/Project64-core/MemoryExceptionFilter.cpp
    ../Source/Project64-core/Multilanguage/Language.cpp
    ../Source/Project64-core/N64System/EmulationThread.cpp
    ../Source/Project64-core/N64System/Enhancement/Enhancement.cpp
    ../Source/Project64-core/N64System/Enhancement/EnhancementFile.cpp
    ../Source/Project64-core/N64System/Enhancement/EnhancementList.cpp
    ../Source/Project64-core/N64System/Enhancement/Enhancements.cpp
    ../Source/Project64-core/N64System/FramePerSecond.cpp
    ../Source/Project64-core/N64System/HostScheduler.cpp
    ../Source/Project64-core/N64System/Interpreter/InterpreterCPU.cpp
    ../Source/Project64-core/N64System/Interpreter/InterpreterOps.cpp
    ../Source/Project64-core/N64System/Interpreter/InterpreterOps32.cpp
    ../Source/Project64-core/N64System/Mips/Audio.cpp
    ../Source/Project64-core/N64System/Mips/Disk.cpp
    ../Source/Project64-core/N64System/Mips/Dma.cpp
    ../Source/Project64-core/N64System/Mips/Eeprom.cpp
    ../Source/Project64-core/N64System/Mips/FlashRam.cpp
    ../Source/Project64-core/N64System/Mips/GBCart.cpp
    ../Source/Project64-core/N64System/Mips/MemoryVirtualMem.cpp
    ../Source/Project64-core/N64System/Mips/Mempak.cpp
    ../Source/Project64-core/N64System/Mips/OpcodeName.cpp
    ../Source/Project64-core/N64System/Mips/PifRam.cpp
    ../Source/Project64-core/N64System/Mips/Register.cpp
    ../Source/Project64-core/N64System/Mips/Rumblepak.cpp
    ../Source/Project64-core/N64System/Mips/Sram.cpp
    ../Source/Project64-core/N64System/Mips/SystemEvents.cpp
    ../Source/Project64-core/N64System/Mips/SystemTiming.cpp
    ../Source/Project64-core/N64System/Mips/TLB.cpp
    ../Source/Project64-core/N64System/Mips/Transferpak.cpp
    ../Source/Project64-core/N64System/CompareLog.cpp
    ../Source/Project64-core/N64System/N64Disk.cpp
    ../Source/Project64-core/N64System/N64Rom.cpp
    ../Source/Project64-core/N64System/N64System.cpp
    ../Source/Project64-core/N64System/Profiling.cpp
    ../Source/Project64-core/N64System/Recompiler/Arm/ArmOps.cpp
    ../Source/Project64-core/N64System/Recompiler/Arm/ArmRecompilerOps.cpp
    ../Source/Project64-core/N64System/Recompiler/Arm/ArmRegInfo.cpp
    ../Source/Project64-core/N64System/Recompiler/CodeBlock.cpp
    ../Source/Project64-core/N64System/Recompiler/CodeSection.cpp
    ../Source/Project64-core/N64System/Recompiler/FunctionInfo.cpp
    ../Source/Project64-core/N64System/Recompiler/FunctionMap.cpp
    ../Source/Project64-core/N64System/Recompiler/LoopAnalysis.cpp
    ../Source/Project64-core/N64System/Recompiler/Recompiler.cpp
    ../Source/Project64-core/N64System/Recompiler/RecompilerCodeLog.cpp
    ../Source/Project64-core/N64System/Recompiler/RecompilerMemory.cpp
    ../Source/Project64-core/N64System/Recompiler/RegBase.cpp
    ../Source/Project64-core/N64System/Recompiler/SectionInfo.cpp
    ../Source/Project64-core/N64System/SpeedLimiter.cpp
    ../Source/Project64-core/N64System/SummerCart.cpp
    ../Source/Project64-core/N64System/SystemGlobals.cpp
    ../Source/Project64-core/Plugins/AudioPlugin.cpp
    ../Source/Project64-core/Plugins/ControllerPlugin.cpp
    ../Source/Project64-core/Plugins/GFXPlugin.cpp
    ../Source/Project64-core/Plugins/Plugin.cpp
    ../Source/Project64-core/Plugins/PluginBase.cpp
    ../Source/Project64-core/Plugins/RSPPlugin.cpp
    ../Source/Project64-core/RomList/RomList.cpp
    ../Source/Project64-core/Settings.cpp
    ../Source/Project64-core/Settings/DebugSettings.cpp
    ../Source/Project64-core/Settings/GameSettings.cpp
    ../Source/Project64-core/Settings/LoggingSettings.cpp
    ../Source/Project64-core/Settings/N64SystemSettings.cpp
    ../Source/Project64-core/Settings/RecompilerSettings.cpp
    ../Source/Project64-core/Settings/SettingType/SettingsType-AppdataEnabled.cpp
    ../Source/Project64-core/Settings/SettingType/SettingsType-AppdataPath.cpp
    ../Source/Project64-core/Settings/SettingType/SettingsType-Application.cpp
    ../Source/Project64-core/Settings/SettingType/SettingsType-ApplicationIndex.cpp
    ../Source/Project64-core/Settings/SettingType/SettingsType-ApplicationPath.cpp
    ../Source/Project64-core/Settings/SettingType/SettingsType-GameSetting.cpp
    ../Source/Project64-core/Settings/SettingType/SettingsType-GameSettingIndex.cpp
    ../Source/Project64-core/Settings/SettingType/SettingsType-RDBCpuType.cpp
    ../Source/Project64-core/Settings/SettingType/SettingsType-RDBOnOff.cpp
    ../Source/Project64-core/Settings/SettingType/SettingsType-RDBRamSize.cpp
    ../Source/Project64-core/Settings/SettingType/SettingsType-RDBSaveChip.cpp
    ../Source/Project64-core/Settings/SettingType/SettingsType-RDBYesNo.cpp
    ../Source/Project64-core/Settings/SettingType/SettingsType-RelativePath.cpp
    ../Source/Project64-core/Settings/SettingType/SettingsType-RomDatabase.cpp
    ../Source/Project64-core/Settings/SettingType/SettingsType-RomDatabaseIndex.cpp
    ../Source/Project64-core/Settings/SettingType/SettingsType-RomDatabaseSetting.cpp
    ../Source/Project64-core/Settings/SettingType/SettingsType-SelectedDirectory.cpp
    ../Source/Project64-core/Settings/SettingType/SettingsType-TempBool.cpp
    ../Source/Project64-core/Settings/SettingType/SettingsType-TempNumber.cpp
    ../Source/Project64-core/Settings/SettingType/SettingsType-TempString.cpp
    ../Source/Project64-core/Settings/SettingType/SettingsType-UserNoteDatabase.cpp
    ../Source/Project64-core/TCPSocket.cpp
    ../Source/Project64-core/TCPTextServer.cpp
    ../RAInterface/RA_Interface.cpp
    wine_xdg_portal.c
    string_conv.c
    portal.c
    pattern_parser.c
    ${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/luna.res
)

set(LUNA_JIT "sljit" CACHE STRING "Recompiler backend")
set_property(CACHE LUNA_JIT PROPERTY STRINGS x86 sljit)
option(LUNA_JIT_COMPARE "Development build that logs CPU state for comparing the interpreter with the recompiler" OFF)

if(LUNA_JIT STREQUAL "sljit")
    target_sources(luna PRIVATE
        ../Source/3rdParty/sljit/sljit_src/sljitLir.c
        ../Source/Project64-core/N64System/Recompiler/sljit/FaultRedirect.cpp
        ../Source/Project64-core/N64System/Recompiler/sljit/SljitHelpers.cpp
        ../Source/Project64-core/N64System/Recompiler/sljit/SljitRecompilerOps.cpp
        ../Source/Project64-core/N64System/Recompiler/sljit/SljitSelfTest.cpp
        ../Source/Project64-core/N64System/Recompiler/sljit/UnwindInfo.cpp
    )
    target_compile_definitions(luna PRIVATE LUNA_SLJIT SLJIT_CONFIG_AUTO=1)
elseif(LUNA_JIT STREQUAL "x86")
    target_sources(luna PRIVATE
        ../Source/Project64-core/N64System/Recompiler/x86/HeavensGate.cpp
        ../Source/Project64-core/N64System/Recompiler/x86/x86ops.cpp
        ../Source/Project64-core/N64System/Recompiler/x86/x86RecompilerOps.cpp
        ../Source/Project64-core/N64System/Recompiler/x86/x86RegInfo.cpp
    )
else()
    message(FATAL_ERROR "LUNA_JIT must be x86 or sljit")
endif()

if(LUNA_JIT_COMPARE)
    target_compile_definitions(luna PRIVATE LUNA_JIT_COMPARE)
elseif(LUNA_JIT STREQUAL "sljit")
    target_compile_definitions(luna PRIVATE SLJIT_DEBUG=0)
endif()

add_executable(Project64 main.cpp)

add_custom_command(
    OUTPUT ${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/luna.res
    COMMAND env ASAN_OPTIONS=detect_leaks=0 ${CMAKE_SOURCE_DIR}/dows-release/wrc
        -I${CMAKE_CURRENT_SOURCE_DIR}
        -I${CMAKE_SOURCE_DIR}/dows-release/include
        -I${CMAKE_SOURCE_DIR}/dows-release/idl
        -o ${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/luna.res
        ${CMAKE_SOURCE_DIR}/../Source/Project64/UserInterface/UIResources.rc
    DEPENDS ${CMAKE_SOURCE_DIR}/../Source/Project64/UserInterface/UIResources.rc
    COMMENT "Compiling luna.rc with wrc"
    VERBATIM
)
add_custom_target(luna_res ALL DEPENDS ${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/luna.res)
target_compile_definitions(luna PRIVATE UNICODE _UNICODE)
target_link_libraries(Project64 PRIVATE dows)
target_link_libraries(Project64 PRIVATE user32)
target_link_libraries(Project64 PRIVATE win32u)
target_link_libraries(Project64 PRIVATE gdi32)
target_link_libraries(Project64 PRIVATE imm32)
target_link_libraries(Project64 PRIVATE atlthunk)
target_link_libraries(Project64 PRIVATE idl)
target_link_libraries(Project64 PRIVATE ole32)
target_link_libraries(Project64 PRIVATE oleaut32)
target_link_libraries(Project64 PRIVATE combase)
target_link_libraries(Project64 PRIVATE coml2)
target_link_libraries(Project64 PRIVATE comctl32)
target_link_libraries(Project64 PRIVATE SDL3)
target_link_libraries(luna PRIVATE m)
target_link_libraries(luna PRIVATE atl)
target_link_libraries(luna PRIVATE OpenSSL::SSL OpenSSL::Crypto)
target_link_libraries(luna PRIVATE PkgConfig::DBUS)
target_link_options(luna PRIVATE "-Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/luna.sym")

target_link_directories(Project64 PRIVATE ${CMAKE_SOURCE_DIR}/dows-release/lib)
target_link_directories(luna PRIVATE ${CMAKE_SOURCE_DIR}/dows-release)

target_include_directories(luna PRIVATE ${CMAKE_SOURCE_DIR}/../Source)

add_dependencies(luna luna_res)

