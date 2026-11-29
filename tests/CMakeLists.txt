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
    test_GainSlider.cpp
    test_CoreState.cpp
    test_ModemProps.cpp
    test_BookmarkTree.cpp
    test_SizerLayout.cpp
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
    ${PROJECT_SOURCE_DIR}/external/tinyxml/tinyxml.cpp
    ${PROJECT_SOURCE_DIR}/external/tinyxml/tinystr.cpp
    ${PROJECT_SOURCE_DIR}/external/tinyxml/tinyxmlparser.cpp
    ${PROJECT_SOURCE_DIR}/external/tinyxml/tinyxmlerror.cpp
)

target_include_directories(cubicsdr_tests PRIVATE
    ${PROJECT_SOURCE_DIR}/src
    ${PROJECT_SOURCE_DIR}/external/doctest
    ${PROJECT_SOURCE_DIR}/external/tinyxml
    ${PROJECT_SOURCE_DIR}/src/util
    ${PROJECT_SOURCE_DIR}/src/viewmodel
)

target_compile_features(cubicsdr_tests PRIVATE cxx_std_14)
target_link_libraries(cubicsdr_tests PRIVATE Threads::Threads)

IF(WIN32)
    # windows.h min/max macros break std::max; the app inherits this define from wxWidgets.
    target_compile_definitions(cubicsdr_tests PRIVATE NOMINMAX)
ENDIF()

add_test(NAME cubicsdr_tests COMMAND cubicsdr_tests)
