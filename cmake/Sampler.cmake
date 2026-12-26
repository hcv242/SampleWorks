# ============================================================================
# Sampler: SampleWorks' multisampler plugin (VST3)
#
# Third-party code, fetched at fixed commits (all header-only):
#   sst-filters, sst-basic-blocks (Surge Synth Team, GPL-3.0) - the filters
#   simde (MIT) - SSE on ARM for sst-filters
#   Signalsmith Stretch, Signalsmith Linear (MIT) - time-stretch
# ============================================================================

option(SAMPLEWORKS_BUILD_SAMPLER "Build the Sampler plugin (VST3)" ON)
if(NOT SAMPLEWORKS_BUILD_SAMPLER)
    return()
endif()

include(FetchContent)
# SOURCE_SUBDIR points nowhere: the sources are fetched, not added as projects
FetchContent_Declare(sw_sst_filters
    GIT_REPOSITORY https://github.com/surge-synthesizer/sst-filters.git
    GIT_TAG 67fcbae3888aabbd0dd52d4a6794d0d7faaa4038
    SOURCE_SUBDIR do-not-add)
FetchContent_Declare(sw_sst_basic_blocks
    GIT_REPOSITORY https://github.com/surge-synthesizer/sst-basic-blocks.git
    GIT_TAG 3680738364876bf5bbd2bfd70b873562eb660916
    SOURCE_SUBDIR do-not-add)
FetchContent_Declare(sw_simde
    GIT_REPOSITORY https://github.com/simd-everywhere/simde.git
    GIT_TAG bebc1b9243b5f0ad56ef83b775dc4e2fba6fb236
    SOURCE_SUBDIR do-not-add)
FetchContent_Declare(sw_signalsmith_stretch
    GIT_REPOSITORY https://github.com/Signalsmith-Audio/signalsmith-stretch.git
    GIT_TAG 88061fd4eda56a2353c5d65c74aa3f4ccf76f9da
    SOURCE_SUBDIR do-not-add)
FetchContent_Declare(sw_signalsmith_linear
    GIT_REPOSITORY https://github.com/Signalsmith-Audio/linear.git
    GIT_TAG 7bb1c8f36794d6980080ce817c91f8da8fe56a66
    SOURCE_SUBDIR do-not-add)
FetchContent_MakeAvailable(sw_sst_filters sw_sst_basic_blocks sw_simde sw_signalsmith_stretch sw_signalsmith_linear)

juce_add_plugin(Sampler
    PRODUCT_NAME "Sampler"
    COMPANY_NAME "SampleWorks"
    BUNDLE_ID "com.sampleworks.sampler"
    PLUGIN_MANUFACTURER_CODE Swrk
    PLUGIN_CODE Smpl
    FORMATS VST3
    IS_SYNTH TRUE
    NEEDS_MIDI_INPUT TRUE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    # The host keeps the keyboard (its computer MIDI keyboard); typed values open
    # a window of their own (SamplerComponents.cpp, makeInlineEditor)
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    VST3_CATEGORIES Instrument Sampler
    # On a Mac, a build installs it in ~/Library/Audio/Plug-Ins/VST3
    COPY_PLUGIN_AFTER_BUILD ${APPLE}
    VERSION ${PROJECT_VERSION})

target_compile_features(Sampler PRIVATE cxx_std_20)
set_target_properties(Sampler PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON)

target_sources(Sampler PRIVATE
    Source/Sampler/SamplerParams.cpp
    Source/Sampler/SamplerParams.h
    Source/Sampler/SamplerModel.cpp
    Source/Sampler/SamplerModel.h
    Source/Sampler/SamplerSampleEdit.cpp
    Source/Sampler/SamplerSampleEdit.h
    Source/Sampler/SamplerFilters.cpp
    Source/Sampler/SamplerFilters.h
    Source/Sampler/SamplerOversampling.h
    Source/Sampler/SamplerFormant.cpp
    Source/Sampler/SamplerFormant.h
    Source/Sampler/SamplerEngine.cpp
    Source/Sampler/SamplerEngine.h
    Source/Sampler/SamplerProcessor.cpp
    Source/Sampler/SamplerProcessor.h
    Source/Sampler/SamplerLook.cpp
    Source/Sampler/SamplerLook.h
    Source/Sampler/SamplerComponents.cpp
    Source/Sampler/SamplerComponents.h
    Source/Sampler/SamplerEditor.cpp
    Source/Sampler/SamplerEditor.h
    # SampleWorks' readers of every instrument format and its loop model
    Source/Sampler/SamplerWavetable.cpp
    Source/Sampler/SamplerWavetable.h
    Source/Sampler/SamplerExport.cpp
    Source/Sampler/SamplerExport.h
    Source/Instrument/InstrumentModel.cpp
    Source/Instrument/InstrumentWriters.cpp
    Source/Instrument/InstrumentWritersMore.cpp
    Source/Instrument/InstrumentWritersBinary.cpp
    Source/Utils/InstrumentReaders.cpp
    Source/Utils/InstrumentReadersMore.cpp
    Source/Utils/InstrumentReadersBinary.cpp
    Source/Utils/InstrumentReadersRoland.cpp
    Source/Utils/InstrumentReadersKontakt.cpp
    Source/Utils/InstrumentReadersKontakt5.cpp
    Source/Utils/InstrumentReadersDisks.cpp
    Source/Utils/InstrumentReadersExs.cpp
    Source/Utils/InstrumentReadersKorg.cpp
    Source/Utils/InstrumentReadersMpc.cpp
    Source/Utils/TempoInfo.cpp
    Source/Utils/Settings.cpp
    Source/Audio/LegacyAudioFormat.cpp
    Source/DSP/LoopEditModel.cpp
    Source/DSP/LoopFinder.cpp
    Source/DSP/LoopEngine.cpp
    Source/DSP/RepitchEngine.cpp)

target_include_directories(Sampler SYSTEM PRIVATE
    "${sw_sst_filters_SOURCE_DIR}/include"
    "${sw_sst_basic_blocks_SOURCE_DIR}/include"
    "${sw_simde_SOURCE_DIR}"
    "${sw_signalsmith_stretch_SOURCE_DIR}/include"
    "${sw_signalsmith_linear_SOURCE_DIR}/include")
target_include_directories(Sampler PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/Source")

target_compile_definitions(Sampler PRIVATE
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_USE_FLAC=1
    JUCE_USE_OGGVORBIS=1
    JUCE_USE_MP3AUDIOFORMAT=1
    JUCE_DISPLAY_SPLASH_SCREEN=0
    SAMPLEWORKS_PLUGIN=1)

if(APPLE)
    # Signalsmith's FFT on Accelerate
    target_compile_definitions(Sampler PRIVATE SIGNALSMITH_USE_ACCELERATE ACCELERATE_NEW_LAPACK)
    target_link_libraries(Sampler PRIVATE "-framework Accelerate")
endif()
if(MSVC)
    # /Zc:__cplusplus: report C++20 (sst-filters checks it); M_PI and friends
    target_compile_options(Sampler PRIVATE /bigobj /utf-8 /Zc:__cplusplus)
    target_compile_definitions(Sampler PRIVATE _USE_MATH_DEFINES NOMINMAX)
endif()

sampleworks_use_sndfile(Sampler PRIVATE)

target_link_libraries(Sampler
    PRIVATE
        juce::juce_audio_utils
        juce::juce_audio_processors
        juce::juce_audio_formats
        juce::juce_dsp
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags)

# The engine's tests, in SampleWorks' test runner
if(TARGET SampleWorksTests)
    set_target_properties(SampleWorksTests PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON)   # sst-filters needs it
    target_sources(SampleWorksTests PRIVATE
        Tests/Unit/SamplerEngineTests.cpp               # Sampler plugin: time stretch and its playhead
        Source/Sampler/SamplerEngine.cpp
        Source/Sampler/SamplerFilters.cpp)
    target_include_directories(SampleWorksTests SYSTEM PRIVATE
        "${sw_sst_filters_SOURCE_DIR}/include"
        "${sw_sst_basic_blocks_SOURCE_DIR}/include"
        "${sw_simde_SOURCE_DIR}"
        "${sw_signalsmith_stretch_SOURCE_DIR}/include"
        "${sw_signalsmith_linear_SOURCE_DIR}/include")
    if(APPLE)
        target_compile_definitions(SampleWorksTests PRIVATE SIGNALSMITH_USE_ACCELERATE ACCELERATE_NEW_LAPACK)
        target_link_libraries(SampleWorksTests PRIVATE "-framework Accelerate")
    endif()
    if(MSVC)
        target_compile_options(SampleWorksTests PRIVATE /bigobj /utf-8 /Zc:__cplusplus)
        target_compile_definitions(SampleWorksTests PRIVATE _USE_MATH_DEFINES NOMINMAX)
    endif()
endif()
