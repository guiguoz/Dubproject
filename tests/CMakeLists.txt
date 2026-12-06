cmake_minimum_required(VERSION 3.22)

# ─────────────────────────────────────────────────────────────────────────────
# Catch2 via FetchContent
# ─────────────────────────────────────────────────────────────────────────────
include(FetchContent)

FetchContent_Declare(
    Catch2
    GIT_REPOSITORY https://github.com/catchorg/Catch2.git
    GIT_TAG        v3.5.4
    GIT_SHALLOW    TRUE
)
FetchContent_MakeAvailable(Catch2)

# ─────────────────────────────────────────────────────────────────────────────
# Cible de tests
# ─────────────────────────────────────────────────────────────────────────────
add_executable(SaxFXTests
    test_placeholder.cpp
    test_midi_mapper.cpp
    test_project.cpp
    test_onnx_inference.cpp
    test_onnx_benchmark.cpp
    test_ai_classifier.cpp
    test_feature_extractor.cpp
    test_ewi_filter.cpp
    # DSP sources (pure C++, no JUCE)
    ../src/engine/Analysis/FeatureExtractor.cpp
    ../src/engine/Analysis/AiContentClassifier.cpp
    ../src/engine/Analysis/OnnxInference.cpp
)

target_include_directories(SaxFXTests PRIVATE
    ../src        # allows #include "dsp/Foo.h"
    .             # allows #include "TestHelpers.h"
)

target_compile_definitions(SaxFXTests PRIVATE
    P0_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/p0"
)

target_link_libraries(SaxFXTests PRIVATE
    Catch2::Catch2WithMain
)

# ONNX Runtime (optional, for AI inference tests)
if(SAXFX_ENABLE_ONNX)
    target_link_libraries(SaxFXTests PRIVATE OnnxRuntime::OnnxRuntime)
    target_compile_definitions(SaxFXTests PRIVATE
        SAXFX_HAS_ONNX=1
        IDENTITY_MODEL_PATH="${CMAKE_CURRENT_SOURCE_DIR}/models/identity.onnx"
        CLASSIFIER_MODEL_PATH="${CMAKE_SOURCE_DIR}/models/content_classifier.onnx"
        CLASSIFIER_NORM_PATH="${CMAKE_SOURCE_DIR}/models/content_classifier_norm.bin"
        DATASET_DIR="${CMAKE_SOURCE_DIR}/data/dataset"
    )
    ort_copy_dll(SaxFXTests)
endif()

target_compile_features(SaxFXTests PRIVATE cxx_std_17)

if(MSVC)
    target_compile_options(SaxFXTests PRIVATE /W4 /WX-)
else()
    target_compile_options(SaxFXTests PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

# Intégration CTest
include(CTest)
include(Catch)
catch_discover_tests(SaxFXTests)

# ─────────────────────────────────────────────────────────────────────────────
# EngineTests — moteur V2, sans JUCE ni ONNX
# ─────────────────────────────────────────────────────────────────────────────
# signalsmith-stretch — charge aussi signalsmith-linear via FetchContent.
# Si déjà ajouté depuis la racine, on réutilise la cible.
if(NOT TARGET signalsmith-stretch)
    add_subdirectory(../third_party/signalsmith-stretch signalsmith-stretch-build)
endif()

add_executable(EngineTests
    engine/test_transport.cpp
    engine/test_scheduler.cpp
    engine/test_slotplayer.cpp
    engine/test_stretchconform.cpp
    engine/test_import.cpp
    engine/test_transition.cpp
    engine/test_scene_energy.cpp
    engine/test_automix.cpp
    engine/test_nulltest.cpp
    engine/test_mono_downmix.cpp
    engine/test_mix_algorithms.cpp
    engine/test_audiograph.cpp
    engine/test_dispatch.cpp
    engine/test_monosub.cpp
    engine/test_tsan.cpp
    engine/test_locking.cpp
    engine/test_sync_p0.cpp
    engine/test_transition_plan.cpp
    engine/test_plan_direct.cpp
    engine/test_transition_policy.cpp
    engine/test_transition_policy_v2.cpp
    engine/test_scene_cycle_transition.cpp
    engine/test_nav_nocapture.cpp
    engine/test_scene_display.cpp
    engine/test_build_ownership.cpp
    engine/test_pattern_ownership.cpp
    engine/test_stopped_nav_play.cpp
    engine/test_repro_silence.cpp
    engine/test_transition_status.cpp
    engine/test_waveform_cache.cpp
    engine/test_dub_policy.cpp
    engine/test_scene_inheritance.cpp
    ../src/engine/SlotPlayer.cpp
    ../src/engine/StretchConform.cpp
    ../src/engine/Analysis/BpmDetector.cpp
    ../src/engine/Analysis/AiContentClassifier.cpp
    ../src/engine/ImportPipeline.cpp
    ../src/engine/SceneTransitionPlan.cpp
    ../src/engine/TransitionPolicy.cpp
    ../src/engine/TransitionEngine.cpp
    ../src/engine/AutoMixDub.cpp
    ../src/engine/AudioGraph.cpp
    ../src/engine/OfflineRender.cpp
    ../src/engine/fx/PingPongDelay.cpp
    ../src/ui/WaveformThreadPool.cpp
)

target_include_directories(EngineTests PRIVATE
    ../src                                   # #include "engine/Transport.h"
    ../src/engine/Analysis                   # #include "engine/Analysis/BpmDetector.h"
    ../third_party/signalsmith-stretch       # signalsmith-stretch.h (root)
    .
)

target_link_libraries(EngineTests PRIVATE
    Catch2::Catch2WithMain
    signalsmith-stretch
)
target_compile_features(EngineTests PRIVATE cxx_std_17)

if(MSVC)
    target_compile_options(EngineTests PRIVATE /W4 /WX-)
else()
    target_compile_options(EngineTests PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

catch_discover_tests(EngineTests)
