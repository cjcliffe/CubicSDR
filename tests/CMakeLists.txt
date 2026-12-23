# CubicSDR C++ unit tests (doctest, vendored under external/doctest).
#
# Configured only when BUILD_TESTING=ON. This target compiles just the
# sources under test plus the doctest entry point; it never links
# wxWidgets, OpenGL, SoapySDR, or liquid-dsp.

enable_testing()

add_executable(cubicsdr_tests
    main.cpp
    test_SpinMutex.cpp
    test_Gradient.cpp
    test_ThreadBlockingQueue.cpp
    test_DataTree.cpp
    test_Timer.cpp
    test_IOThread.cpp
    test_Frequency.cpp
    test_WaterfallRing.cpp
    test_WaterfallPacer.cpp
    test_WaterfallLps.cpp
    test_ScopeSpectrum.cpp
    test_SDRPacer.cpp
    test_AudioMixer.cpp
    test_DemodReselect.cpp
    test_DemodCycle.cpp
    test_ResampleGuard.cpp
    test_StereoDsp.cpp
    test_RdsDsp.cpp
    test_RdsFraming.cpp
    test_DemodTextSink.cpp
    test_AnalogAgc.cpp
    test_SquelchState.cpp
    test_MeterBallistics.cpp
    test_MeterRange.cpp
    test_LevelSpread.cpp
    test_FmSquelch.cpp
    test_RateGate.cpp
    test_SpectrumDsp.cpp
    test_AudioDeviceMatch.cpp
    test_TuneRange.cpp
    test_StringUtil.cpp
    test_FileUtil.cpp
    test_SplitUtil.cpp
    test_ColorTheme.cpp
    test_DemodMarkers.cpp
    test_SpectrumTicks.cpp
    test_TunerStep.cpp
    test_TunerLayout.cpp
    test_ModeSelector.cpp
    test_WaterfallHover.cpp
    test_WaterfallDrag.cpp
    test_ScopeCarousel.cpp
    test_SerialPorts.cpp
    test_GainSlider.cpp
    test_CoreState.cpp
    test_ModemProps.cpp
    test_BookmarkTree.cpp
    test_SizerLayout.cpp
    test_CwDecoder.cpp
    test_Ft8Decode.cpp
    test_WsprDecode.cpp
    test_RttyDecode.cpp
    ${PROJECT_SOURCE_DIR}/external/ft8lib/ft8/constants.c
    ${PROJECT_SOURCE_DIR}/external/ft8lib/ft8/crc.c
    ${PROJECT_SOURCE_DIR}/external/ft8lib/ft8/decode.c
    ${PROJECT_SOURCE_DIR}/external/ft8lib/ft8/encode.c
    ${PROJECT_SOURCE_DIR}/external/ft8lib/ft8/ldpc.c
    ${PROJECT_SOURCE_DIR}/external/ft8lib/ft8/message.c
    ${PROJECT_SOURCE_DIR}/external/ft8lib/ft8/text.c
    ${PROJECT_SOURCE_DIR}/external/ft8lib/common/monitor.c
    ${PROJECT_SOURCE_DIR}/external/ft8lib/fft/kiss_fft.c
    ${PROJECT_SOURCE_DIR}/external/ft8lib/fft/kiss_fftr.c
    ${PROJECT_SOURCE_DIR}/external/wsprd/wsprd/fano.c
    ${PROJECT_SOURCE_DIR}/external/wsprd/wsprd/nhash.c
    ${PROJECT_SOURCE_DIR}/external/wsprd/wsprd/tab.c
    ${PROJECT_SOURCE_DIR}/external/wsprd/wsprd/wsprd.c
    ${PROJECT_SOURCE_DIR}/external/wsprd/wsprd/wsprd_utils.c
    ${PROJECT_SOURCE_DIR}/external/wsprd/wsprd/wsprsim_utils.c
    ${PROJECT_SOURCE_DIR}/external/minimodem/minimodem/fsk.c
    ${PROJECT_SOURCE_DIR}/external/minimodem/minimodem/baudot.c
    ${PROJECT_SOURCE_DIR}/external/minimodem/minimodem/databits_baudot.c
    ${PROJECT_SOURCE_DIR}/src/modules/modem/soundcard/Ft8Slot.cpp
    ${PROJECT_SOURCE_DIR}/src/modules/modem/soundcard/WsprSlot.cpp
    ${PROJECT_SOURCE_DIR}/src/modules/modem/soundcard/RttyEngine.cpp
    ${PROJECT_SOURCE_DIR}/src/util/Gradient.cpp
    ${PROJECT_SOURCE_DIR}/src/util/DataTree.cpp
    ${PROJECT_SOURCE_DIR}/src/util/Timer.cpp
    ${PROJECT_SOURCE_DIR}/src/util/Frequency.cpp
    ${PROJECT_SOURCE_DIR}/src/util/StringUtil.cpp
    ${PROJECT_SOURCE_DIR}/src/util/FileUtil.cpp
    ${PROJECT_SOURCE_DIR}/src/visual/ColorTheme.cpp
    ${PROJECT_SOURCE_DIR}/src/util/Gradient.cpp
    ${PROJECT_SOURCE_DIR}/src/visual/WaterfallRing.cpp
    ${PROJECT_SOURCE_DIR}/src/visual/WaterfallPacer.cpp
    ${PROJECT_SOURCE_DIR}/src/sdr/SDRPacer.cpp
    ${PROJECT_SOURCE_DIR}/src/audio/AudioMixer.cpp
    ${PROJECT_SOURCE_DIR}/src/IOThread.cpp
    ${tinyxml2_SOURCE_DIR}/tinyxml2.cpp
)

target_include_directories(cubicsdr_tests PRIVATE
    ${PROJECT_SOURCE_DIR}/src
    ${PROJECT_SOURCE_DIR}/external/doctest
    ${PROJECT_SOURCE_DIR}/external/ft8lib
    ${PROJECT_SOURCE_DIR}/external/wsprd
    ${PROJECT_SOURCE_DIR}/external/minimodem
    ${PROJECT_SOURCE_DIR}/src/util
    ${PROJECT_SOURCE_DIR}/src/viewmodel
    ${tinyxml2_SOURCE_DIR}
)

target_compile_features(cubicsdr_tests PRIVATE cxx_std_14)
target_link_libraries(cubicsdr_tests PRIVATE Threads::Threads)

IF(WIN32)
    # windows.h min/max macros break std::max.
    target_compile_definitions(cubicsdr_tests PRIVATE NOMINMAX)
ENDIF()

add_test(NAME cubicsdr_tests COMMAND cubicsdr_tests)
