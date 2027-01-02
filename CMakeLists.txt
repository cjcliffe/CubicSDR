cmake_minimum_required(VERSION 3.21...3.28)

project (CubicSDR)

add_compile_options($<$<CXX_COMPILER_ID:MSVC>:/MP>)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake/Modules/")

if(POLICY CMP0169)
    cmake_policy(SET CMP0169 OLD)
endif()

include(FetchContent)

FetchContent_Declare(
    rtaudio
    GIT_REPOSITORY https://github.com/thestk/rtaudio.git
    GIT_TAG 6.0.1
    GIT_SHALLOW TRUE
)
FetchContent_Declare(
    tinyxml2
    GIT_REPOSITORY https://github.com/leethomason/tinyxml2.git
    GIT_TAG 11.0.0
    GIT_SHALLOW TRUE
)
FetchContent_GetProperties(tinyxml2)
if(NOT tinyxml2_POPULATED)
    FetchContent_Populate(tinyxml2)
endif()

SET(CUBICSDR_VERSION_MAJOR "0")
SET(CUBICSDR_VERSION_MINOR "3")
SET(CUBICSDR_VERSION_PATCH "1")
SET(CUBICSDR_VERSION_SUFFIX "-alpha")
SET(CUBICSDR_VERSION "${CUBICSDR_VERSION_MAJOR}.${CUBICSDR_VERSION_MINOR}.${CUBICSDR_VERSION_PATCH}${CUBICSDR_VERSION_SUFFIX}")

SET(CPACK_PACKAGE_VERSION "${CUBICSDR_VERSION_MAJOR}.${CUBICSDR_VERSION_MINOR}.${CUBICSDR_VERSION_PATCH}")
SET(CPACK_PACKAGE_VERSION_MAJOR ${CUBICSDR_VERSION_MAJOR})
SET(CPACK_PACKAGE_VERSION_MINOR ${CUBICSDR_VERSION_MINOR})
SET(CPACK_PACKAGE_VERSION_PATCH ${CUBICSDR_VERSION_PATCH})
set(CPACK_PACKAGE_VENDOR "cubicproductions")

set(CUBICSDR_COMPILE_DEFINITIONS "")
set(CUBICSDR_INCLUDE_DIRS "")
set(CUBICSDR_COMPILE_OPTIONS "")

SET (CUSTOM_BUILD OFF CACHE BOOL "Enable custom build options")
# Build options for custom deploys, optimization and debugging
IF(CUSTOM_BUILD)
    SET (CUBICSDR_BUILD_TITLE CACHE STRING "Custom Title")
    # bundle flags
    SET (CUBICSDR_INSTALL_NAME CACHE "CubicSDR" "Installation Name")
    SET (CUBICSDR_INSTALL_TITLE CACHE "CubicSDR" "Installation Title")
    # feature flags
    SET (CUBICSDR_ENABLE_VIEW_DEMOD ON CACHE BOOL "Enable Second Demodulator Spectrum/Waterfall view.")
    SET (CUBICSDR_ENABLE_VIEW_SCOPE ON CACHE BOOL "Enable Demodulator Scope/Spectrum view.")
    SET (CUBICSDR_ENABLE_ABOUT_DIALOG ON CACHE BOOL "Enable About Dialog.")
    SET (CUBICSDR_DEFAULT_HIDE_BOOKMARKS OFF CACHE BOOL "Hide Bookmarks by Default.")
    SET (CUBICSDR_MODEM_EXCLUDE CACHE "" "Comma-separated list of modems to exclude.")    

    IF (NOT CUBICSDR_MODEM_EXCLUDE STREQUAL "")
        list(APPEND CUBICSDR_COMPILE_DEFINITIONS
            "CUBICSDR_MODEM_EXCLUDE=\"${CUBICSDR_MODEM_EXCLUDE}\""
        )
    ENDIF()
ELSE()
    SET (CUBICSDR_BUILD_TITLE "CubicSDR v${CUBICSDR_VERSION}")
    # bundle flags
    SET (CUBICSDR_INSTALL_NAME "CubicSDR")
    SET (CUBICSDR_INSTALL_TITLE "CubicSDR ${CUBICSDR_VERSION} Installer")
    # feature flags
    SET (CUBICSDR_ENABLE_VIEW_DEMOD ON)
    SET (CUBICSDR_ENABLE_VIEW_SCOPE ON)
    SET (CUBICSDR_DEFAULT_HIDE_BOOKMARKS OFF)
    SET (CUBICSDR_ENABLE_ABOUT_DIALOG ON)
    SET (CUBICSDR_EXCLUDE_MODEM "")    
ENDIF()

IF(CUBICSDR_ENABLE_VIEW_DEMOD)
    list(APPEND CUBICSDR_COMPILE_DEFINITIONS CUBICSDR_ENABLE_VIEW_DEMOD=1)
ENDIF()

IF(CUBICSDR_ENABLE_VIEW_SCOPE)
    list(APPEND CUBICSDR_COMPILE_DEFINITIONS CUBICSDR_ENABLE_VIEW_SCOPE=1)
ENDIF()

IF(CUBICSDR_DEFAULT_HIDE_BOOKMARKS)
    list(APPEND CUBICSDR_COMPILE_DEFINITIONS CUBICSDR_DEFAULT_HIDE_BOOKMARKS=1)
ENDIF()

IF(CUBICSDR_ENABLE_ABOUT_DIALOG)
    list(APPEND CUBICSDR_COMPILE_DEFINITIONS CUBICSDR_ENABLE_ABOUT_DIALOG=1)
ENDIF()

list(APPEND CUBICSDR_COMPILE_DEFINITIONS
    "CUBICSDR_INSTALL_NAME=\"${CUBICSDR_INSTALL_NAME}\""
    "CUBICSDR_VERSION=\"${CUBICSDR_VERSION}\""
    "CUBICSDR_BUILD_TITLE=\"${CUBICSDR_BUILD_TITLE}\""
)

SET (ENABLE_DIGITAL_LAB OFF CACHE BOOL "Enable 'Digital Lab' testing features.")
IF(ENABLE_DIGITAL_LAB)
list(APPEND CUBICSDR_COMPILE_DEFINITIONS ENABLE_DIGITAL_LAB=1)
ENDIF()

set(USE_HAMLIB OFF CACHE BOOL "Support hamlib for radio control functions.")

if (USE_HAMLIB)
    find_package(hamlib REQUIRED)
    
    if (NOT HAMLIB_FOUND)
        message(FATAL_ERROR "hamlib development files not found...")
    endif ()
    
    list(APPEND CUBICSDR_INCLUDE_DIRS ${HAMLIB_INCLUDE_DIR})
    if (MSVC AND PTHREADS_WIN32_INCLUDE_DIR)
        list(APPEND CUBICSDR_INCLUDE_DIRS ${PTHREADS_WIN32_INCLUDE_DIR})
    endif ()
    list(APPEND OTHER_LIBRARIES ${HAMLIB_LIBRARY})

    list(APPEND CUBICSDR_COMPILE_DEFINITIONS USE_HAMLIB)
endif ()

macro(configure_files srcDir destDir globStr)
    message(STATUS "Copying ${srcDir}/${globStr} to directory ${destDir}")
    make_directory(${destDir})

    file(GLOB templateFiles RELATIVE ${srcDir} ${srcDir}/${globStr})
    foreach(templateFile ${templateFiles})
        set(srcTemplatePath ${srcDir}/${templateFile})
        message(STATUS "Configuring file ${templateFile}")
        if(NOT IS_DIRECTORY ${srcTemplatePath})
            configure_file(
                    ${srcTemplatePath}
                    ${destDir}/${templateFile}
                    COPYONLY)
        endif(NOT IS_DIRECTORY ${srcTemplatePath})
    endforeach(templateFile)
endmacro(configure_files)

macro(configure_files_recurse srcDir destDir)
    message(STATUS "Configuring directory ${destDir}")
    make_directory(${destDir})

    file(GLOB_RECURSE templateFiles RELATIVE ${srcDir} ${srcDir}/*)
    foreach(templateFile ${templateFiles})
        set(srcTemplatePath ${srcDir}/${templateFile})
        message(STATUS "Configuring file ${templateFile}")
        if(NOT IS_DIRECTORY ${srcTemplatePath})
            configure_file(
                    ${srcTemplatePath}
                    ${destDir}/${templateFile}
                    COPYONLY)
        endif(NOT IS_DIRECTORY ${srcTemplatePath})
    endforeach(templateFile)
endmacro(configure_files_recurse)

if( CMAKE_SIZEOF_VOID_P EQUAL 8 )
    MESSAGE( "64 bit compiler detected" )
    SET( EX_PLATFORM 64 )
    if( CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64)$" )
        SET( EX_PLATFORM_NAME "arm64" )
    else()
        SET( EX_PLATFORM_NAME "x64" )
    endif()
else( CMAKE_SIZEOF_VOID_P EQUAL 8 ) 
    MESSAGE( "32 bit compiler detected" )
    SET( EX_PLATFORM 32 )
    if( CMAKE_SYSTEM_PROCESSOR MATCHES "^arm" )
        SET( EX_PLATFORM_NAME "armhf" )
    else()
        SET( EX_PLATFORM_NAME "x86" )
    endif()
endif( CMAKE_SIZEOF_VOID_P EQUAL 8 )


SET( CMAKE_RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR}/${EX_PLATFORM_NAME})
SET( CMAKE_RUNTIME_OUTPUT_DIRECTORY_DEBUG ${PROJECT_BINARY_DIR}/${EX_PLATFORM_NAME})
SET( CMAKE_RUNTIME_OUTPUT_DIRECTORY_RELEASE ${PROJECT_BINARY_DIR}/${EX_PLATFORM_NAME})

IF (MSVC)
    unset(HAMLIB_DLLS CACHE)
    get_filename_component(HAMLIB_BASE_DIR "${HAMLIB_LIBRARY}" DIRECTORY)
    get_filename_component(HAMLIB_BASE_DIR "${HAMLIB_BASE_DIR}" DIRECTORY)
    get_filename_component(HAMLIB_BASE_DIR "${HAMLIB_BASE_DIR}" DIRECTORY)
    file(GLOB HAMLIB_DLLS "${HAMLIB_BASE_DIR}/bin/libhamlib-*.dll" "${HAMLIB_BASE_DIR}/bin/libwinpthread-*.dll"
        "${HAMLIB_BASE_DIR}/bin/libgcc_s_*.dll")
ENDIF(MSVC)

find_package(OpenGL REQUIRED)
find_package(Liquid REQUIRED)
IF (MSVC AND LIQUID_BUILTINS_LIB)
    # Static liquid-dsp needs clang's runtime builtins for _Complex codegen
    # (__mulsc3 etc.); build.py provides the path, manual configures pass it.
    list(APPEND LIQUID_LIBRARIES "${LIQUID_BUILTINS_LIB}")
ENDIF()
list(APPEND CUBICSDR_INCLUDE_DIRS ${LIQUID_INCLUDES})
SET(OTHER_LIBRARIES ${OTHER_LIBRARIES} ${LIQUID_LIBRARIES})

find_package(Wsjtx REQUIRED)
list(APPEND CUBICSDR_INCLUDE_DIRS ${WSJTX_INCLUDES})
SET(OTHER_LIBRARIES ${OTHER_LIBRARIES} ${WSJTX_LIBRARIES})

find_package(SoapySDR "0.4.0" NO_MODULE REQUIRED)
list(APPEND CUBICSDR_INCLUDE_DIRS ${SOAPY_SDR_INCLUDE_DIR})
SET(OTHER_LIBRARIES ${SOAPY_SDR_LIBRARY} ${OTHER_LIBRARIES})
list(APPEND CUBICSDR_COMPILE_DEFINITIONS USE_SOAPY_SDR=1)

find_package(Threads REQUIRED)

option(BUILD_TESTING "Build CubicSDR C++ unit tests" OFF)
IF(BUILD_TESTING)
    enable_testing()
    add_subdirectory(tests)
ENDIF()

find_program(CCACHE "ccache")
if(CCACHE)
    set(CMAKE_C_COMPILER_LAUNCHER ${CCACHE})
    set(CMAKE_CXX_COMPILER_LAUNCHER ${CCACHE})
    if(APPLE)
        set(CMAKE_OBJCXX_COMPILER_LAUNCHER ${CCACHE})
    endif()
    set(ENV{CCACHE_SLOPPINESS} pch_defines,time_macros)
endif(CCACHE)

IF (WIN32)
    set(BUILD_INSTALLER OFF CACHE BOOL "Build Installer")
    
    # Audio device selection is not mandatory, dummy audio device is used if none are compiled in.
    # Can also compile support for more than one simultaneously.
    set(USE_AUDIO_DS ON CACHE BOOL "Include support for DirectSound")
    set(USE_AUDIO_WASAPI OFF CACHE BOOL "Include support for WASAPI Audio")
    # TODO:
    # set(USE_AUDIO_ASIO OFF CACHE BOOL "Include support for ASIO Audio")

    # WASAPI
    IF(USE_AUDIO_WASAPI)
        list(APPEND CUBICSDR_COMPILE_DEFINITIONS __WINDOWS_WASAPI__)
        IF (NOT MSVC)    
            SET(OTHER_LIBRARIES ${OTHER_LIBRARIES} -luuid -lksuser)
        ENDIF(NOT MSVC)
    ENDIF(USE_AUDIO_WASAPI)

    # DirectSound
    IF (USE_AUDIO_DS)
        list(APPEND CUBICSDR_COMPILE_DEFINITIONS __WINDOWS_DS__)
        IF (MSVC)    
            SET(OTHER_LIBRARIES ${OTHER_LIBRARIES} dsound.lib)
        ELSE (MSVC)
            SET(OTHER_LIBRARIES ${OTHER_LIBRARIES} -ldsound)
        ENDIF (MSVC)
    ENDIF(USE_AUDIO_DS)

    # Multimedia timer for 1ms scheduling granularity (frame pacing).
    IF (MSVC)
        SET(OTHER_LIBRARIES ${OTHER_LIBRARIES} winmm.lib)
    ELSE (MSVC)
        SET(OTHER_LIBRARIES ${OTHER_LIBRARIES} -lwinmm)
    ENDIF (MSVC)
  
    SET(USE_MINGW_PATCH OFF CACHE BOOL "Add some missing functions when compiling against mingw liquid-dsp.")
    IF (USE_MINGW_PATCH) 
        SET(CMAKE_CXX_STANDARD_LIBRARIES "${CMAKE_CXX_STANDARD_LIBRARIES} legacy_stdio_definitions.lib libgcc.a")
        list(APPEND CUBICSDR_COMPILE_DEFINITIONS MINGW_PATCH=1)
        SET (GCC_LINKDIR "" CACHE STRING "")
        IF (GCC_LINKDIR)
            link_directories("${GCC_LINKDIR}")
        ENDIF()
    ENDIF()
ENDIF (WIN32)

MACRO(use_included_rtaudio)
    FetchContent_GetProperties(rtaudio)
    if(NOT rtaudio_POPULATED)
        FetchContent_Populate(rtaudio)
    endif()
    SET (cubicsdr_sources
        ${cubicsdr_sources}
        ${rtaudio_SOURCE_DIR}/RtAudio.cpp
    )
    SET (cubicsdr_headers
        ${cubicsdr_headers}
        ${rtaudio_SOURCE_DIR}/RtAudio.h
    )
    SOURCE_GROUP("_ext-RTAudio" FILES ${rtaudio_SOURCE_DIR}/RtAudio.cpp ${rtaudio_SOURCE_DIR}/RtAudio.h)
    list(APPEND CUBICSDR_INCLUDE_DIRS ${rtaudio_SOURCE_DIR})
    IF(MSVC)
        set_source_files_properties(
            ${rtaudio_SOURCE_DIR}/RtAudio.cpp
            PROPERTIES COMPILE_OPTIONS /wd4996)
    ENDIF()
ENDMACRO(use_included_rtaudio)

IF (UNIX AND NOT APPLE)
    set(BUILD_DEB OFF CACHE BOOL "Build DEB")

    SET(USE_SYSTEM_RTAUDIO OFF CACHE BOOL "Use the system RtAudio which in turn provides OSS, ALSA, JACK, PulseAudio support depending on how it was compiled")

    SET(LIQUID_LIB liquid)
    SET(OTHER_LIBRARIES ${OTHER_LIBRARIES} dl)

    IF(USE_SYSTEM_RTAUDIO)
        find_package(RtAudio)
        SET(OTHER_LIBRARIES ${OTHER_LIBRARIES} ${RTAUDIO_LIBRARIES})
        list(APPEND CUBICSDR_COMPILE_OPTIONS ${RTAUDIO_DEFINITIONS})
        list(APPEND CUBICSDR_INCLUDE_DIRS ${RTAUDIO_INCLUDE_DIR})
    ELSE(USE_SYSTEM_RTAUDIO)
        SET(USE_AUDIO_PULSE ON CACHE BOOL "Use Pulse Audio")
        SET(USE_AUDIO_JACK OFF CACHE BOOL "Use Jack Audio")
        SET(USE_AUDIO_ALSA OFF CACHE BOOL "Use ALSA Audio")
        SET(USE_AUDIO_OSS OFF CACHE BOOL "Use OSS Audio")

        use_included_rtaudio()

        IF(USE_AUDIO_PULSE)
           SET (OTHER_LIBRARIES ${OTHER_LIBRARIES} pulse-simple pulse)
           list(APPEND CUBICSDR_COMPILE_DEFINITIONS __LINUX_PULSE__)
        ENDIF(USE_AUDIO_PULSE)

        IF(USE_AUDIO_JACK)
           find_package(Jack)
           SET (OTHER_LIBRARIES ${OTHER_LIBRARIES} ${JACK_LIBRARIES})
           list(APPEND CUBICSDR_COMPILE_DEFINITIONS __UNIX_JACK__)
           list(APPEND CUBICSDR_INCLUDE_DIRS ${JACK_INCLUDE_DIRS})
        ENDIF(USE_AUDIO_JACK)

        IF(USE_AUDIO_ALSA)
           find_package(ALSA REQUIRED)
           list(APPEND CUBICSDR_INCLUDE_DIRS ${ALSA_INCLUDE_DIRS})
           SET (OTHER_LIBRARIES ${OTHER_LIBRARIES} ${ALSA_LIBRARIES})
           list(APPEND CUBICSDR_COMPILE_DEFINITIONS __LINUX_ALSA__)
        ENDIF(USE_AUDIO_ALSA)

        IF(USE_AUDIO_OSS)
           SET (OTHER_LIBRARIES ${OTHER_LIBRARIES} oss)
           list(APPEND CUBICSDR_COMPILE_DEFINITIONS __LINUX_OSS__)
        ENDIF(USE_AUDIO_OSS)
    ENDIF(USE_SYSTEM_RTAUDIO)
ELSE(UNIX AND NOT APPLE)
    use_included_rtaudio()
ENDIF(UNIX AND NOT APPLE)

IF (APPLE)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0")
  
    find_library(LIQUID_LIB liquid REQUIRED)
    IF(CMAKE_INSTALL_PREFIX)
        link_directories(${CMAKE_INSTALL_PREFIX}/lib)
    ENDIF(CMAKE_INSTALL_PREFIX)

    list(APPEND CUBICSDR_COMPILE_DEFINITIONS __MACOSX_CORE__)

   FIND_LIBRARY(COREAUDIO_LIBRARY CoreAudio)
   SET (OTHER_LIBRARIES ${COREAUDIO_LIBRARY} ${OTHER_LIBRARIES})
   set(BUNDLE_APP OFF CACHE BOOL "Bundle Application")

ENDIF (APPLE)

set(BGFX_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(BGFX_AMALGAMATED ON CACHE BOOL "" FORCE)
set(BGFX_BUILD_TOOLS OFF CACHE BOOL "" FORCE)
set(BGFX_INSTALL OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
    bgfx.cmake
    GIT_REPOSITORY https://github.com/bkaradzic/bgfx.cmake.git
    GIT_TAG v1.172.9657-622
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(bgfx.cmake)
FetchContent_Declare(
    glm
    GIT_REPOSITORY https://github.com/g-truc/glm.git
    GIT_TAG 1.0.3
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(glm)
FetchContent_Declare(
    imgui
    GIT_REPOSITORY https://github.com/ocornut/imgui.git
    GIT_TAG v1.93.0
    GIT_SHALLOW TRUE
)
FetchContent_GetProperties(imgui)
if(NOT imgui_POPULATED)
    FetchContent_Populate(imgui)
endif()
IF (UNIX AND NOT APPLE AND "$ENV{CUBICSDR_NO_LIBDECOR}" STREQUAL "")
    find_package(PkgConfig QUIET)
    IF (NOT PkgConfig_FOUND)
        MESSAGE(FATAL_ERROR
            "pkg-config is required on Linux to detect libdecor.")
    ENDIF()
    pkg_check_modules(CUBICSDR_WAYLAND QUIET wayland-client)
    IF (CUBICSDR_WAYLAND_FOUND)
        pkg_check_modules(CUBICSDR_LIBDECOR QUIET libdecor-0)
        IF (NOT CUBICSDR_LIBDECOR_FOUND)
            MESSAGE(FATAL_ERROR
                "libdecor-0 development files not found; the Linux build would "
                "have no Wayland window title bar. Install libdecor-0-dev and a "
                "decoration plugin (libdecor-0-plugin-1-cairo or "
                "libdecor-0-plugin-1-gtk), or set CUBICSDR_NO_LIBDECOR=1 to "
                "build without them.")
        ENDIF()
        execute_process(
            COMMAND ${PKG_CONFIG_EXECUTABLE} --variable=libdir libdecor-0
            OUTPUT_VARIABLE CUBICSDR_LIBDECOR_LIBDIR
            OUTPUT_STRIP_TRAILING_WHITESPACE)
        file(GLOB CUBICSDR_LIBDECOR_PLUGINS
            "${CUBICSDR_LIBDECOR_LIBDIR}/libdecor/plugins-1/*.so"
            "${CUBICSDR_LIBDECOR_LIBDIR}/libdecor/plugins-1/*.so.*")
        IF (NOT CUBICSDR_LIBDECOR_PLUGINS)
            MESSAGE(FATAL_ERROR
                "No libdecor decoration plugin found under "
                "${CUBICSDR_LIBDECOR_LIBDIR}/libdecor/plugins-1; Wayland windows "
                "would have no title bar. Install libdecor-0-plugin-1-cairo or "
                "libdecor-0-plugin-1-gtk, or set CUBICSDR_NO_LIBDECOR=1 to "
                "build without them.")
        ENDIF()
    ENDIF()
ENDIF()
set(SDL_WAYLAND_LIBDECOR ON CACHE BOOL "" FORCE)
set(SDL_WAYLAND_LIBDECOR_SHARED ON CACHE BOOL "" FORCE)
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TESTS OFF CACHE BOOL "" FORCE)
set(SDL_AUDIO OFF CACHE BOOL "" FORCE)
set(SDL_RENDER OFF CACHE BOOL "" FORCE)
set(SDL_CAMERA OFF CACHE BOOL "" FORCE)
set(SDL_GPU OFF CACHE BOOL "" FORCE)
set(SDL_OPENGL OFF CACHE BOOL "" FORCE)
set(SDL_OPENGLES OFF CACHE BOOL "" FORCE)
set(SDL_VULKAN OFF CACHE BOOL "" FORCE)
set(SDL_JOYSTICK OFF CACHE BOOL "" FORCE)
set(SDL_HAPTIC OFF CACHE BOOL "" FORCE)
set(SDL_SENSOR OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
    SDL3
    GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
    GIT_TAG release-3.4.20
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(SDL3)
if(TARGET SDL3::SDL3)
    set(SDL_LINK_TARGET SDL3::SDL3)
else()
    set(SDL_LINK_TARGET SDL3::SDL3-static)
endif()
list(APPEND CUBICSDR_INCLUDE_DIRS
    ${imgui_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/src/ui/imgui
    ${PROJECT_SOURCE_DIR}/src/ui/imgui/shaders/generated
)
SET(OTHER_LIBRARIES ${OTHER_LIBRARIES} bgfx bimg_decode glm::glm ${SDL_LINK_TARGET} pngdecode)


SET (cubicsdr_sources
    ${cubicsdr_sources}
    src/CubicSDR.cpp
    src/AppServices.cpp
    src/AppFrame.cpp
    src/AppFrame_Menus.cpp
    src/AppFrame_Handlers.cpp
    src/AppFrame_Keyboard.cpp
    src/AppFrame_Hamlib.cpp
    src/AppConfig.cpp
    src/IOThread.cpp
    src/visual/ModemPropsCanvas.cpp
    src/BookmarkMgr.cpp
    src/SessionMgr.cpp
    src/sdr/SDRDeviceInfo.cpp
    src/sdr/SDRPostThread.cpp
    src/sdr/SDREnumerator.cpp
    src/sdr/SoapySDRThread.cpp
    src/sdr/SDRPacer.cpp
    src/sdr/SDRPacerThread.cpp
    src/demod/DemodulatorPreThread.cpp
    src/demod/DemodulatorThread.cpp
    src/demod/DemodulatorWorkerThread.cpp
    src/demod/DemodulatorInstance.cpp
    src/demod/DemodulatorMgr.cpp
    src/modules/modem/Modem.cpp
    src/modules/modem/ModemAnalog.cpp
    src/modules/modem/ModemDigital.cpp
    src/modules/modem/analog/ModemAM.cpp
    src/modules/modem/analog/ModemCW.cpp
    src/modules/modem/analog/ModemDSB.cpp
    src/modules/modem/analog/ModemFM.cpp
    src/modules/modem/analog/ModemNBFM.cpp
    src/modules/modem/analog/ModemFMStereo.cpp
    src/modules/modem/analog/ModemIQ.cpp
    src/modules/modem/analog/ModemLSB.cpp
    src/modules/modem/analog/ModemUSB.cpp
    src/modules/modem/soundcard/ModemFT8.cpp
    src/modules/modem/soundcard/Ft8Slot.cpp
    src/modules/modem/soundcard/ModemJT65.cpp
    src/modules/modem/soundcard/Jt65Slot.cpp
    src/modules/modem/soundcard/ModemJT9.cpp
    src/modules/modem/soundcard/Jt9Slot.cpp
    src/modules/modem/soundcard/ModemJTTY.cpp
    src/modules/modem/soundcard/JttySlot.cpp
    src/modules/modem/soundcard/ModemJS8.cpp
    src/modules/modem/soundcard/Js8Slot.cpp
    src/modules/modem/soundcard/ModemQ65.cpp
    src/modules/modem/soundcard/Q65Slot.cpp
    src/modules/modem/soundcard/ModemWSPR.cpp
    src/modules/modem/soundcard/WsprSlot.cpp
    src/modules/modem/soundcard/ModemRTTY.cpp
    src/modules/modem/soundcard/RttyEngine.cpp
    external/minimodem/minimodem/fsk.c
    external/minimodem/minimodem/baudot.c
    external/minimodem/minimodem/databits_baudot.c
    src/audio/AudioThread.cpp
    src/audio/AudioMixer.cpp
    src/audio/AudioSinkThread.cpp
    src/audio/AudioSinkFileThread.cpp
    src/audio/AudioFile.cpp
    src/audio/AudioFileWAV.cpp
    src/util/Gradient.cpp
    src/util/Timer.cpp
    src/util/FontScale.cpp
    src/util/DataTree.cpp
    src/util/Frequency.cpp
    src/util/StringUtil.cpp
    src/util/FileUtil.cpp
    src/visual/WaterfallRing.cpp
    src/visual/ColorTheme.cpp
    src/visual/MeterCanvas.cpp
    src/visual/TuningCanvas.cpp
    src/visual/ModeSelectorCanvas.cpp
    src/visual/ScopeCanvas.cpp
    src/visual/SpectrumCanvas.cpp
    src/visual/WaterfallCanvas.cpp
    src/visual/WaterfallPacer.cpp
    src/visual/GainCanvas.cpp

    src/process/VisualProcessor.cpp
    src/process/ScopeVisualProcessor.cpp
    src/process/SpectrumVisualProcessor.cpp
    src/process/FFTVisualDataThread.cpp
    src/process/FFTDataDistributor.cpp
    src/process/SpectrumVisualDataThread.cpp
    src/ui/imgui/imgui_bgfx.cpp
    src/ui/imgui/ShellCanvas.cpp
    src/ui/imgui/DemodPopupState.cpp
    src/ui/imgui/DialogState.cpp
    src/ui/imgui/DeviceDialogState.cpp
    src/ui/imgui/AboutDialogState.cpp
    src/ui/imgui/PortDialogState.cpp
    src/ui/imgui/MenuState.cpp
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    src/visual/BookmarkCanvas.cpp

    ${tinyxml2_SOURCE_DIR}/tinyxml2.cpp
)

IF(ENABLE_DIGITAL_LAB)
    SET (cubicsdr_sources
        ${cubicsdr_sources}
        src/ui/imgui/DigitalConsoleState.cpp
        src/modules/modem/digital/ModemASK.cpp
        src/modules/modem/digital/ModemAPSK.cpp
        src/modules/modem/digital/ModemBPSK.cpp
        src/modules/modem/digital/ModemDPSK.cpp
        src/modules/modem/digital/ModemGMSK.cpp
        src/modules/modem/digital/ModemPSK.cpp
        src/modules/modem/digital/ModemOOK.cpp
        src/modules/modem/digital/ModemST.cpp
        src/modules/modem/digital/ModemSQAM.cpp
        src/modules/modem/digital/ModemQAM.cpp
        src/modules/modem/digital/ModemQPSK.cpp
        src/modules/modem/digital/ModemFSK.cpp
    )
ENDIF()

SET (cubicsdr_headers
    ${cubicsdr_headers}
    src/CubicSDRDefs.h
    src/CubicSDR.h
    src/AppFrame.h
    src/AppConfig.h
    src/ui/imgui/KeyEvent.h
    src/ui/imgui/DialogState.h
    src/ui/imgui/DeviceDialogState.h
    src/ui/imgui/AboutDialogState.h
    src/ui/imgui/PortDialogState.h
    src/ui/imgui/MenuState.h
    src/IOThread.h
    src/visual/ModemPropsCanvas.h
    src/BookmarkMgr.h
    src/SessionMgr.h
    src/sdr/SDRDeviceInfo.h
    src/sdr/SDRPostThread.h
    src/sdr/SDREnumerator.h
    src/sdr/SoapySDRThread.h
    src/demod/DemodulatorPreThread.h
    src/demod/DemodulatorThread.h
    src/demod/DemodulatorWorkerThread.h
    src/demod/DemodulatorInstance.h
    src/demod/DemodulatorMgr.h
    src/demod/DemodDefs.h
    src/modules/modem/Modem.h
    src/modules/modem/ModemAnalog.h
    src/modules/modem/ModemDigital.h
    src/modules/modem/analog/ModemAM.h
    src/modules/modem/analog/ModemCW.h
    src/modules/modem/analog/CwDecoder.h
    src/modules/modem/analog/ModemDSB.h
    src/modules/modem/analog/ModemFM.h
    src/modules/modem/analog/ModemNBFM.h
    src/modules/modem/analog/ModemFMStereo.h
    src/modules/modem/analog/ModemIQ.h
    src/modules/modem/analog/ModemLSB.h
    src/modules/modem/analog/ModemUSB.h
    src/modules/modem/soundcard/ModemFT8.h
    src/modules/modem/soundcard/Ft8Slot.h
    src/modules/modem/soundcard/ModemWSPR.h
    src/modules/modem/soundcard/WsprSlot.h
    src/modules/modem/soundcard/ModemRTTY.h
    src/modules/modem/soundcard/RttyEngine.h
    src/audio/AudioThread.h
    src/audio/AudioSinkThread.h
    src/audio/AudioSinkFileThread.h
    src/audio/AudioFile.h
    src/audio/AudioFileWAV.h
    src/util/Gradient.h
    src/util/Timer.h
	src/util/ThreadBlockingQueue.h
    src/util/FontScale.h
    src/util/DataTree.h
    src/util/Frequency.h
	src/util/SpinMutex.h
    src/visual/WaterfallRing.h
    src/visual/ColorTheme.h
    src/visual/MeterCanvas.h
    src/visual/TuningCanvas.h
    src/visual/ModeSelectorCanvas.h
    src/visual/ScopeCanvas.h
    src/visual/SpectrumCanvas.h
    src/visual/WaterfallCanvas.h
    src/visual/WaterfallPacer.h
    src/visual/GainCanvas.h

    src/process/VisualProcessor.h
    src/process/ScopeVisualProcessor.h
    src/process/SpectrumVisualProcessor.h
    src/process/FFTVisualDataThread.h
    src/process/FFTDataDistributor.h
    src/process/SpectrumVisualDataThread.h
    src/visual/BookmarkCanvas.h

    ${tinyxml2_SOURCE_DIR}/tinyxml2.h
)

IF(ENABLE_DIGITAL_LAB)
SET (cubicsdr_headers
    ${cubicsdr_headers}
    src/ui/imgui/DigitalConsoleState.h
    src/modules/modem/digital/ModemASK.h
    src/modules/modem/digital/ModemAPSK.h
    src/modules/modem/digital/ModemBPSK.h
    src/modules/modem/digital/ModemDPSK.h
    src/modules/modem/digital/ModemGMSK.h
    src/modules/modem/digital/ModemPSK.h
    src/modules/modem/digital/ModemOOK.h
    src/modules/modem/digital/ModemST.h
    src/modules/modem/digital/ModemSQAM.h
    src/modules/modem/digital/ModemQAM.h
    src/modules/modem/digital/ModemQPSK.h
    src/modules/modem/digital/ModemFSK.h
)    
ENDIF()


IF (USE_HAMLIB)
    SET (cubicsdr_headers
        ${cubicsdr_headers}
        src/rig/RigThread.h
        src/util/SerialPorts.h
    )
    SET (cubicsdr_sources
        ${cubicsdr_sources}
        src/rig/RigThread.cpp
        src/util/SerialPorts.cpp
    )

    IF(WIN32)
        SET(OTHER_LIBRARIES ${OTHER_LIBRARIES} setupapi)
    ENDIF()
ENDIF()




set(REG_EXT "[^/]*([.]cpp|[.]c|[.]h|[.]hpp)$")

SOURCE_GROUP("Base" REGULAR_EXPRESSION "src/${REG_EXT}")
SOURCE_GROUP("SDR" REGULAR_EXPRESSION "src/sdr/${REG_EXT}")
IF(USE_HAMLIB)
    SOURCE_GROUP("Rig" REGULAR_EXPRESSION "src/rig/${REG_EXT}")
ENDIF()
SOURCE_GROUP("Demodulator" REGULAR_EXPRESSION "src/demod/${REG_EXT}")
SOURCE_GROUP("Modem" REGULAR_EXPRESSION "src/modules/modem/${REG_EXT}")
SOURCE_GROUP("Modem\\Analog" REGULAR_EXPRESSION "src/modules/modem/analog/${REG_EXT}")
SOURCE_GROUP("Modem\\Soundcard" REGULAR_EXPRESSION "src/modules/modem/soundcard/${REG_EXT}")
IF(ENABLE_DIGITAL_LAB)
SOURCE_GROUP("Modem\\Digital" REGULAR_EXPRESSION "src/modules/modem/digital/${REG_EXT}")
ENDIF()
SOURCE_GROUP("Audio" REGULAR_EXPRESSION "src/audio/${REG_EXT}")
SOURCE_GROUP("Utility" REGULAR_EXPRESSION "src/util/${REG_EXT}")
SOURCE_GROUP("Visual" REGULAR_EXPRESSION "src/visual/${REG_EXT}")
SOURCE_GROUP("Process" REGULAR_EXPRESSION "src/process/${REG_EXT}")
SOURCE_GROUP("UI" REGULAR_EXPRESSION "src/ui/${REG_EXT}")
SOURCE_GROUP("_ext-TinyXML2" FILES ${tinyxml2_SOURCE_DIR}/tinyxml2.cpp ${tinyxml2_SOURCE_DIR}/tinyxml2.h)

list(APPEND CUBICSDR_INCLUDE_DIRS
    ${PROJECT_SOURCE_DIR}/src/sdr
    ${PROJECT_SOURCE_DIR}/src/demod
    ${PROJECT_SOURCE_DIR}/src/modules
    ${PROJECT_SOURCE_DIR}/src/modules/modem
    ${PROJECT_SOURCE_DIR}/src/modules/modem/digital
    ${PROJECT_SOURCE_DIR}/src/modules/modem/analog
    ${PROJECT_SOURCE_DIR}/src/modules/modem/soundcard
    ${PROJECT_SOURCE_DIR}/src/audio
    ${PROJECT_SOURCE_DIR}/src/util
    ${PROJECT_SOURCE_DIR}/src/viewmodel
    ${PROJECT_SOURCE_DIR}/src/visual
    ${PROJECT_SOURCE_DIR}/src/process
    ${PROJECT_SOURCE_DIR}/src/ui
    ${PROJECT_SOURCE_DIR}/src/rig
    ${PROJECT_SOURCE_DIR}/src
    ${PROJECT_SOURCE_DIR}/external/minimodem
    ${tinyxml2_SOURCE_DIR}
)

add_library(pngdecode OBJECT src/ui/imgui/png_decode.cpp)
target_include_directories(pngdecode PRIVATE ${CUBICSDR_INCLUDE_DIRS} ${imgui_SOURCE_DIR})
target_compile_features(pngdecode PRIVATE cxx_std_20)
target_link_libraries(pngdecode PRIVATE bimg_decode bgfx glm::glm)

set(RES_FILES "")
if(MINGW OR MSVC)
 set(RES_FILES ${PROJECT_SOURCE_DIR}/cubicsdr.rc)
 set(CMAKE_RC_COMPILER_INIT windres)
 ENABLE_LANGUAGE(RC)
 IF(EX_PLATFORM EQUAL 64)
    SET(RC_TARGET "pe-x86-64")
 ELSE(EX_PLATFORM EQUAL 64)
    SET(RC_TARGET "pe-i386")
 ENDIF(EX_PLATFORM EQUAL 64)

 SET(CMAKE_RC_COMPILE_OBJECT "<CMAKE_RC_COMPILER> -O coff <DEFINES> -i <SOURCE> -o <OBJECT>")
endif(MINGW OR MSVC)

macro(cubicsdr_apply_target_settings target)
    if(CUBICSDR_COMPILE_DEFINITIONS)
        target_compile_definitions(${target} PRIVATE ${CUBICSDR_COMPILE_DEFINITIONS})
    endif()
    if(CUBICSDR_INCLUDE_DIRS)
        target_include_directories(${target} PRIVATE ${CUBICSDR_INCLUDE_DIRS})
    endif()
    if(CUBICSDR_COMPILE_OPTIONS)
        target_compile_options(${target} PRIVATE ${CUBICSDR_COMPILE_OPTIONS})
    endif()
    target_compile_features(${target} PRIVATE cxx_std_14)
    target_link_libraries(${target} PRIVATE Threads::Threads)
endmacro()

IF (NOT BUNDLE_APP)
    configure_files(${PROJECT_SOURCE_DIR}/icon ${CMAKE_BINARY_DIR}/${EX_PLATFORM_NAME} CubicSDR.ico)
    IF(MSVC)
		IF(USE_HAMLIB)
		    configure_files(${HAMLIB_BASE_DIR}/bin/ ${CMAKE_BINARY_DIR}/${EX_PLATFORM_NAME} "libhamlib-*.dll")
		    configure_files(${HAMLIB_BASE_DIR}/bin/ ${CMAKE_BINARY_DIR}/${EX_PLATFORM_NAME} "libwinpthread-*.dll")
		    configure_files(${HAMLIB_BASE_DIR}/bin/ ${CMAKE_BINARY_DIR}/${EX_PLATFORM_NAME} "libgcc_s_*.dll")
		ENDIF(USE_HAMLIB)
    ENDIF()
    add_executable(CubicSDR ${cubicsdr_sources} ${cubicsdr_headers} ${RES_FILES})
    target_link_libraries(CubicSDR PRIVATE ${OPENGL_LIBRARIES} ${OTHER_LIBRARIES})
    cubicsdr_apply_target_settings(CubicSDR)
ENDIF (NOT BUNDLE_APP)

IF (MSVC)
  set_target_properties(CubicSDR PROPERTIES WIN32_EXECUTABLE TRUE)
  target_compile_definitions(CubicSDR PRIVATE
    $<$<CONFIG:Debug>:_WINDOWS;WIN32_LEAN_AND_MEAN>
    $<$<CONFIG:RelWithDebInfo>:_WINDOWS;WIN32_LEAN_AND_MEAN>
    $<$<CONFIG:Release>:_WINDOWS;WIN32_LEAN_AND_MEAN>
    $<$<CONFIG:MinSizeRel>:_WINDOWS;WIN32_LEAN_AND_MEAN>
  )
  set_target_properties (CubicSDR PROPERTIES OUTPUT_NAME "${CUBICSDR_INSTALL_NAME}")

ENDIF(MSVC)

IF ((WIN32 OR (UNIX AND NOT APPLE)) AND BUNDLE_SOAPY_MODS)
    target_compile_definitions(CubicSDR PRIVATE BUNDLE_SOAPY_MODS=1)
    IF (BUNDLED_MODS_ONLY)
        target_compile_definitions(CubicSDR PRIVATE BUNDLED_MODS_ONLY=1)
    ENDIF()
ENDIF()

IF (APPLE)
    list(APPEND CUBICSDR_COMPILE_DEFINITIONS HAVE_TYPE_TRAITS=1)
    list(APPEND CUBICSDR_COMPILE_OPTIONS -mmacosx-version-min=11.0)
ENDIF(APPLE)

IF (APPLE AND BUNDLE_APP)
    PROJECT(CubicSDR)
    set(CPACK_BINARY_DRAGNDROP ON)
 
    SET(MACOSX_BUNDLE_BUNDLE_NAME CubicSDR)
    SET(CPACK_APPLE_BUNDLE_ID "com.cubicproductions.cubicsdr")    
    set(CUBICSDR_CODE_SIGN OFF CACHE BOOL "Code Signing")
    
    set(BUNDLE_SOAPY_MODS OFF CACHE BOOL "Bundle local SoapySDR modules")

    IF (BUNDLE_SOAPY_MODS)
        list(APPEND CUBICSDR_COMPILE_DEFINITIONS BUNDLE_SOAPY_MODS=1)
        set(BUNDLED_MODS_ONLY OFF CACHE BOOL "Use bundled mods only")
        IF (BUNDLED_MODS_ONLY)
        list(APPEND CUBICSDR_COMPILE_DEFINITIONS BUNDLED_MODS_ONLY=1)
        ENDIF()
    ENDIF()

    list(APPEND CUBICSDR_COMPILE_DEFINITIONS _OSX_APP_)
      
    ADD_EXECUTABLE(CubicSDR 
        MACOSX_BUNDLE 
        ${cubicsdr_sources}
        ${cubicsdr_headers} 
        ${PROJECT_SOURCE_DIR}/icon/CubicSDR.icns
    ) 
    
    SET_SOURCE_FILES_PROPERTIES(
        ${PROJECT_SOURCE_DIR}/icon/CubicSDR.icns
        PROPERTIES
        MACOSX_PACKAGE_LOCATION Resources
    )

    target_link_libraries(CubicSDR PRIVATE ${OPENGL_LIBRARIES} ${OTHER_LIBRARIES})
    cubicsdr_apply_target_settings(CubicSDR)
    SET_TARGET_PROPERTIES(CubicSDR PROPERTIES
        MACOSX_BUNDLE TRUE
        MACOSX_BUNDLE_INFO_STRING "CubicSDR Open-Source Software-Defined Radio Application"
        MACOSX_BUNDLE_BUNDLE_NAME "CubicSDR"
        MACOSX_BUNDLE_BUNDLE_VERSION "${CUBICSDR_VERSION}"
        MACOSX_BUNDLE_LONG_VERSION_STRING "${CUBICSDR_VERSION_MAJOR}.${CUBICSDR_VERSION_MINOR}.${CUBICSDR_VERSION_PATCH}${CUBICSDR_VERSION_SUFFIX}"
        MACOSX_BUNDLE_SHORT_VERSION_STRING "${CUBICSDR_VERSION_MAJOR}.${CUBICSDR_VERSION_MINOR}.${CUBICSDR_VERSION_PATCH}"
        MACOSX_BUNDLE_GUI_IDENTIFIER "com.cubicproductions.cubicsdr"
        MACOSX_BUNDLE_ICON_FILE "CubicSDR.icns"
        MACOSX_BUNDLE_COPYRIGHT "Copyright 2015 Charles J. Cliffe. All Rights Reserved."
    )
    
    SET(APPS "${CMAKE_BINARY_DIR}/${EX_PLATFORM_NAME}/CubicSDR.app")
    # SET(CMAKE_INSTALL_RPATH_USE_LINK_PATH FALSE)
    # SET(CMAKE_BUILD_WITH_INSTALL_RPATH FALSE)
        
    IF (BUNDLE_SOAPY_MODS)
    message(STATUS "SOAPY_ROOT: ${CMAKE_INSTALL_PREFIX}")
    SET(SOAPY_SDR_MOD_PATH "${CMAKE_INSTALL_PREFIX}/lib/SoapySDR/modules*")
    message(STATUS "SOAPY_SDR_MOD_PATH: ${SOAPY_SDR_MOD_PATH}")
    
    file(GLOB SOAPY_MODS ${SOAPY_SDR_MOD_PATH}/*.so)
    
    FOREACH(SOAPY_MOD_FILE ${SOAPY_MODS})
            INSTALL( FILES "${SOAPY_MOD_FILE}"
                DESTINATION "${APPS}/Contents/MacOS/modules"
                COMPONENT Runtime
            )
    ENDFOREACH()

    file(GLOB SDRPLAY_MOD ${SOAPY_SDR_MOD_PATH}/libsdrPlaySupport.*)
    IF(SDRPLAY_MOD)
        INSTALL(FILES "${PROJECT_SOURCE_DIR}/docs/SDRplay-API-NOTICE.txt"
            DESTINATION "${APPS}/Contents/Resources"
            COMPONENT Runtime)
    ENDIF()

    ENDIF(BUNDLE_SOAPY_MODS)

    SET_TARGET_PROPERTIES(CubicSDR PROPERTIES MACOSX_BUNDLE_INFO_PLIST "${PROJECT_SOURCE_DIR}/cmake/CubicSDRInfo.plist.in")

    INSTALL(CODE "
       SET(BU_COPY_FULL_FRAMEWORK_CONTENTS ON)
       include(BundleUtilities)
       if(NOT COMMAND gp_resolve_item_override)
         function(gp_resolve_item_override context item exepath dirs resolved_item_var resolved_var)
           if(\"x\${ARGV4}\" STREQUAL \"xresolved_item\" AND \"x\${ARGV5}\" STREQUAL \"xresolved\" AND NOT \${ARGV5} AND \"\${item}\" MATCHES \"^@rpath/(.+)$\")
             set(candidate \"\${CMAKE_INSTALL_PREFIX}/lib/\${CMAKE_MATCH_1}\")
             if(EXISTS \"\${candidate}\")
               set(\${resolved_item_var} \"\${candidate}\" PARENT_SCOPE)
               set(\${resolved_var} 1 PARENT_SCOPE)
             endif()
           endif()
         endfunction()
       endif()
       fixup_bundle(\"${APPS}\"   \"\"   \"/usr/local/lib\;${CMAKE_INSTALL_PREFIX}/lib\")
       " COMPONENT Runtime)

    IF (BUNDLE_SOAPY_MODS)
       FOREACH(SOAPY_MOD_FILE ${SOAPY_MODS})
           GET_FILENAME_COMPONENT(SOAPY_MOD_NAME ${SOAPY_MOD_FILE} NAME)
           message(STATUS "Bundling ${SOAPY_MOD_NAME} from ${SOAPY_MOD_FILE}")
           INSTALL(CODE "
               if(NOT COMMAND gp_resolve_item_override)
                 function(gp_resolve_item_override context item exepath dirs resolved_item_var resolved_var)
                   if(\"x\${ARGV4}\" STREQUAL \"xresolved_item\" AND \"x\${ARGV5}\" STREQUAL \"xresolved\" AND NOT \${ARGV5} AND \"\${item}\" MATCHES \"^@rpath/(.+)$\")
                     set(candidate \"\${CMAKE_INSTALL_PREFIX}/lib/\${CMAKE_MATCH_1}\")
                     if(EXISTS \"\${candidate}\")
                       set(\${resolved_item_var} \"\${candidate}\" PARENT_SCOPE)
                       set(\${resolved_var} 1 PARENT_SCOPE)
                     endif()
                   endif()
                 endfunction()
               endif()
               fixup_bundle(\"${APPS}\"   \"${APPS}/Contents/MacOS/modules/${SOAPY_MOD_NAME}\"   \"/usr/local/lib\;${CMAKE_INSTALL_PREFIX}/lib\")
              " COMPONENT Runtime)
       ENDFOREACH()
   ENDIF(BUNDLE_SOAPY_MODS)
   
   IF (CUBICSDR_CODE_SIGN)
       SET (CUBICSDR_CERT "3rd Party Mac Developer Application: [Name]" CACHE STRING "Code signing certificate name.")
       MESSAGE(STATUS "Code Signing Enabled: ${CUBICSDR_CERT}")        
  
       CONFIGURE_FILE(
         "${PROJECT_SOURCE_DIR}/cmake/code_sign.sh.in"
         "${CMAKE_CURRENT_BINARY_DIR}/code_sign.sh"
        )
        CONFIGURE_FILE(
          "${PROJECT_SOURCE_DIR}/cmake/dmg_sign.sh.in"
          "${CMAKE_CURRENT_BINARY_DIR}/dmg_sign.sh"
         )
  
        ADD_CUSTOM_COMMAND(
            TARGET CubicSDR
            COMMAND chmod ARGS +x ${CMAKE_CURRENT_BINARY_DIR}/code_sign.sh ${CMAKE_CURRENT_BINARY_DIR}/dmg_sign.sh
        )

        INSTALL(CODE "
            execute_process(
                COMMAND ${CMAKE_COMMAND} -E echo \"Signing code..\"
                COMMAND \"${CMAKE_CURRENT_BINARY_DIR}/code_sign.sh\"
            )"
        COMPONENT Runtime)
  
        ADD_CUSTOM_COMMAND(
            TARGET CubicSDR
            POST_BUILD
            COMMAND ${CMAKE_CPACK_COMMAND}
            COMMAND ${CMAKE_COMMAND} -E echo "Signing package.."
            COMMAND "${CMAKE_CURRENT_BINARY_DIR}/dmg_sign.sh" WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
        )
   ENDIF(CUBICSDR_CODE_SIGN)
   
   
   INSTALL(CODE "
       VERIFY_APP(\"${APPS}\")
       " COMPONENT Runtime)

   IF (NOT CUBICSDR_CODE_SIGN)
       INSTALL(CODE "
           file(GLOB ADHOC_LIBS \"${APPS}/Contents/Frameworks/*.dylib\" \"${APPS}/Contents/MacOS/modules/*.so\")
           foreach(ADHOC_LIB \${ADHOC_LIBS})
               execute_process(COMMAND /usr/bin/codesign --force --sign - \"\${ADHOC_LIB}\")
           endforeach()
           execute_process(COMMAND /usr/bin/codesign --force --deep --sign - \"${APPS}\")
       " COMPONENT Runtime)
   ENDIF()

   INSTALL(TARGETS CubicSDR
       BUNDLE DESTINATION . COMPONENT Runtime
   )

   include(CPack)
ENDIF()

IF(APPLE AND NOT BUNDLE_APP)
    IF (NOT CMAKE_INSTALL_PREFIX)
        SET(CMAKE_INSTALL_PREFIX "/usr/")
    ENDIF()

    set(CMAKE_MODULE_LINKER_FLAGS "${CMAKE_MODULE_LINKER_FLAGS} -Wl,-z,relro")
    set(CMAKE_SHARED_LINKER_FLAGS "${CMAKE_SHARED_LINKER_FLAGS} -Wl,-z,relro")

    INSTALL(TARGETS CubicSDR DESTINATION bin)
        install(FILES 
            ${PROJECT_SOURCE_DIR}/src/CubicSDR.png
        DESTINATION share/cubicsdr)

    CONFIGURE_FILE(
      "${PROJECT_SOURCE_DIR}/cmake/cmake_uninstall.cmake.in"
      "${CMAKE_CURRENT_BINARY_DIR}/cmake_uninstall.cmake"
       @ONLY IMMEDIATE)
    ADD_CUSTOM_TARGET(uninstall
      "${CMAKE_COMMAND}" -P "${CMAKE_CURRENT_BINARY_DIR}/cmake_uninstall.cmake") 
          
ENDIF ()


IF (WIN32 AND NOT BUILD_INSTALLER)
    
    INSTALL(TARGETS CubicSDR DESTINATION bin)

    IF(USE_HAMLIB)
        FOREACH(HAMLIB_DLL ${HAMLIB_DLLS})
            message(STATUS "Copying Hamlib DLL: ${HAMLIB_DLL}")
            INSTALL( FILES ${HAMLIB_DLL}
                DESTINATION bin
            )
        ENDFOREACH()
    ENDIF()

    INSTALL(FILES 
        ${PROJECT_SOURCE_DIR}/src/CubicSDR.png
     DESTINATION share/cubicsdr)

ENDIF()

IF (WIN32 AND BUILD_INSTALLER)
    set(BUNDLE_SOAPY_MODS OFF CACHE BOOL "Bundle local SoapySDR modules")

    set(CPACK_GENERATOR NSIS)
    set(CPACK_PACKAGE_NAME "${CUBICSDR_INSTALL_NAME}")
    set(CPACK_NSIS_DISPLAY_NAME "${CUBICSDR_INSTALL_TITLE}")
    set(CPACK_PACKAGE_VENDOR "Charles J. Cliffe")
    set(CPACK_PACKAGE_INSTALL_DIRECTORY "${CUBICSDR_INSTALL_NAME}")
    SET(CPACK_NSIS_INSTALLED_ICON_NAME "CubicSDR.ico")
    SET(CPACK_RESOURCE_FILE_LICENSE "${PROJECT_SOURCE_DIR}/LICENSE") 
    set(CPACK_PACKAGE_ICON "${PROJECT_SOURCE_DIR}/icon\\\\NSIS_Header.bmp")
    IF(EX_PLATFORM EQUAL 64)
        SET(CPACK_NSIS_INSTALL_ROOT "$PROGRAMFILES64")
        SET(CPACK_NSIS_PACKAGE_NAME "${CUBICSDR_INSTALL_NAME}")
        SET(CPACK_PACKAGE_INSTALL_REGISTRY_KEY "${CUBICSDR_INSTALL_NAME} ${CPACK_PACKAGE_VERSION}")
        set(CMAKE_CL_64 TRUE)    # This gets around a bug in the CPack installer name generation for MinGW 64-bit since 2.8
    ELSE(EX_PLATFORM EQUAL 64)
        SET(CPACK_NSIS_INSTALL_ROOT "$PROGRAMFILES")
        SET(CPACK_NSIS_PACKAGE_NAME "${CUBICSDR_INSTALL_NAME} (x86)")
        SET(CPACK_PACKAGE_INSTALL_REGISTRY_KEY "${CUBICSDR_INSTALL_NAME} ${CPACK_PACKAGE_VERSION} (x86)")
        set(CMAKE_CL_64 FALSE)
    ENDIF(EX_PLATFORM EQUAL 64)
    SET(BUNDLE_MSVC_REDIST "" CACHE STRING "Visual C++ Redistributable")

    set(CPACK_NSIS_EXECUTABLES_DIRECTORY ".") 
    # Remove a previous install from this folder first: stale DLLs and modules
    # left behind by an older version break the new binaries. Only folders that
    # already contain our executable are wiped.
    set(CPACK_NSIS_EXTRA_PREINSTALL_COMMANDS "
  IfFileExists \\\"$INSTDIR\\\\${CUBICSDR_INSTALL_NAME}.exe\\\" 0 +3
    DetailPrint \\\"Removing previous install from $INSTDIR\\\"
    RMDir /r \\\"$INSTDIR\\\"
")
    install(TARGETS CubicSDR RUNTIME DESTINATION .)

    install(FILES 
        ${PROJECT_SOURCE_DIR}/icon/CubicSDR.ico
        DESTINATION .)

    IF(USE_HAMLIB)
        FOREACH(HAMLIB_DLL ${HAMLIB_DLLS})
            message(STATUS "Copying Hamlib DLL: ${HAMLIB_DLL}")
            INSTALL( FILES 
                ${HAMLIB_DLL}
            DESTINATION .)
        ENDFOREACH()
    ENDIF()

    IF (BUNDLE_SOAPY_MODS)
        target_compile_definitions(CubicSDR PRIVATE BUNDLE_SOAPY_MODS=1)
        set(BUNDLED_MODS_ONLY OFF CACHE BOOL "Use bundled mods only")
        IF (BUNDLED_MODS_ONLY)
        target_compile_definitions(CubicSDR PRIVATE BUNDLED_MODS_ONLY=1)
        ENDIF()
        
        # Normalize to forward slashes: a native backslashed root would embed
        # invalid escapes in the generated install script.
        file(TO_CMAKE_PATH "${SOAPY_SDR_ROOT}" SOAPY_SDR_ROOT)
        file(GLOB SOAPY_BINS ${SOAPY_SDR_ROOT}/bin/*.dll)
        file(GLOB SOAPY_MODS ${SOAPY_SDR_ROOT}/lib/SoapySDR/modules*/*.dll)
        message(STATUS "SOAPY_BINS: ${SOAPY_BINS}")
        message(STATUS "SOAPY_MODS: ${SOAPY_MODS}")
        install(FILES ${SOAPY_BINS} DESTINATION .)
        install(FILES ${SOAPY_MODS} DESTINATION modules)
        IF(EXISTS "${SOAPY_SDR_ROOT}/bin/sdrplay_api.dll")
            install(FILES "${PROJECT_SOURCE_DIR}/docs/SDRplay-API-NOTICE.txt" DESTINATION .)
        ENDIF()
    ENDIF(BUNDLE_SOAPY_MODS)
    
        set(CPACK_PACKAGE_EXECUTABLES CubicSDR "CubicSDR")

    IF (MSVC)
        IF (BUNDLE_MSVC_REDIST)
            message(STATUS "BUNDLE_MSVC_REDIST: ${BUNDLE_MSVC_REDIST}")
            cmake_path(GET BUNDLE_MSVC_REDIST FILENAME BUNDLE_MSVC_REDIST_FN)
            message(STATUS "BUNDLE_MSVC_REDIST_FN: ${BUNDLE_MSVC_REDIST_FN}")
            # Normalize to forward slashes (same invalid-escape reason as above);
            # the NSIS command below uses only the filename.
            file(TO_CMAKE_PATH "${BUNDLE_MSVC_REDIST}" BUNDLE_MSVC_REDIST)
            install(PROGRAMS ${BUNDLE_MSVC_REDIST} DESTINATION vc_redist)
            set(CPACK_NSIS_EXTRA_INSTALL_COMMANDS "ExecWait '\\\"$INSTDIR\\\\vc_redist\\\\${BUNDLE_MSVC_REDIST_FN}\\\" /passive /norestart'")
        ENDIF()        
    ENDIF (MSVC)
          
          
    INCLUDE(CPack)    
ENDIF (WIN32 AND BUILD_INSTALLER)


IF(UNIX AND NOT APPLE AND WSJTX_LIBRARIES MATCHES "\\.so$")
    # libwsjtx builds shared; ship it as a private library with an
    # $ORIGIN-relative rpath. Covers both the DEB and plain installs.
    # (A static .a skips this via the suffix test.)
    install(FILES ${WSJTX_LIBRARIES} DESTINATION lib/cubicsdr)
    set_target_properties(CubicSDR PROPERTIES INSTALL_RPATH "$ORIGIN/../lib/cubicsdr")
ENDIF()

IF (UNIX AND NOT APPLE AND BUILD_DEB) 
    set(CPACK_GENERATOR DEB)
    set(CPACK_PACKAGE_NAME "CubicSDR")
    set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
     SET(CPACK_DEBIAN_PACKAGE_MAINTAINER "Charles J. Cliffe <cj@cubicproductions.com>")
    SET(CPACK_DEBIAN_PACKAGE_DESCRIPTION "CubicSDR Software Defined Radio application v${CUBICSDR_VERSION}")
    SET(CPACK_DEBIAN_PACKAGE_SECTION "comm")
    SET(CPACK_DEBIAN_PACKAGE_RECOMMENDS
        "libdecor-0-0, libdecor-0-plugin-1-cairo | libdecor-0-plugin-1-gtk")
        SET(CPACK_RESOURCE_FILE_LICENSE "${CMAKE_SOURCE_DIR}/LICENSE")
    SET(CPACK_PACKAGE_FILE_NAME "${CPACK_PACKAGE_NAME}-${CPACK_PACKAGE_VERSION}-${EX_PLATFORM_NAME}")

    IF (CMAKE_INSTALL_PREFIX_INITIALIZED_TO_DEFAULT)
        SET(CMAKE_INSTALL_PREFIX "/usr" CACHE PATH "Install prefix" FORCE)
    ENDIF()
    # The DEB generator lays the package out under CPACK_PACKAGING_INSTALL_PREFIX,
    # so it must agree with CMAKE_INSTALL_PREFIX or the installed icon and
    # desktop entry land in the wrong place.
    SET(CPACK_PACKAGING_INSTALL_PREFIX "${CMAKE_INSTALL_PREFIX}")
    target_compile_definitions(CubicSDR PRIVATE _FORTIFY_SOURCE=2)
        
    set(CMAKE_MODULE_LINKER_FLAGS "${CMAKE_MODULE_LINKER_FLAGS} -Wl,-z,relro")
    set(CMAKE_SHARED_LINKER_FLAGS "${CMAKE_SHARED_LINKER_FLAGS} -Wl,-z,relro")

    CONFIGURE_FILE("${CMAKE_CURRENT_SOURCE_DIR}/cmake/CubicSDR.desktop.in"
            "${CMAKE_CURRENT_BINARY_DIR}/CubicSDR.desktop" @ONLY IMMEDIATE)

    INSTALL(TARGETS CubicSDR DESTINATION bin)
        install(FILES 
            ${PROJECT_SOURCE_DIR}/src/CubicSDR.png
        DESTINATION share/cubicsdr)

    INSTALL(FILES "${CMAKE_CURRENT_BINARY_DIR}/CubicSDR.desktop" 
        DESTINATION share/applications)
        
    INCLUDE(CPack)
ENDIF()
IF(UNIX AND NOT APPLE AND NOT BUILD_DEB)
    IF (NOT CMAKE_INSTALL_PREFIX)
        SET(CMAKE_INSTALL_PREFIX "/usr/")
    ENDIF()

    set(CMAKE_MODULE_LINKER_FLAGS "${CMAKE_MODULE_LINKER_FLAGS} -Wl,-z,relro")
    set(CMAKE_SHARED_LINKER_FLAGS "${CMAKE_SHARED_LINKER_FLAGS} -Wl,-z,relro")
 
    CONFIGURE_FILE("${CMAKE_CURRENT_SOURCE_DIR}/cmake/CubicSDR.desktop.in"
            "${CMAKE_CURRENT_BINARY_DIR}/CubicSDR.desktop" @ONLY IMMEDIATE)

    INSTALL(TARGETS CubicSDR DESTINATION bin)
 
    INSTALL(FILES 
            ${PROJECT_SOURCE_DIR}/src/CubicSDR.png
            DESTINATION share/cubicsdr)


    INSTALL(FILES "${CMAKE_CURRENT_BINARY_DIR}/CubicSDR.desktop"
            DESTINATION share/applications)

    CONFIGURE_FILE(
      "${PROJECT_SOURCE_DIR}/cmake/cmake_uninstall.cmake.in"
      "${CMAKE_CURRENT_BINARY_DIR}/cmake_uninstall.cmake"
       @ONLY IMMEDIATE)
    ADD_CUSTOM_TARGET(uninstall
      "${CMAKE_COMMAND}" -P "${CMAKE_CURRENT_BINARY_DIR}/cmake_uninstall.cmake") 

ENDIF()
