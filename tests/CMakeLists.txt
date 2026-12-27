# Advanced EQ unit tests (JUCE UnitTest framework, run via CTest).
#
# The tests link against the plugin's shared-code static library
# (the `AdvancedEQ` target created by juce_add_plugin), so DSP classes and
# the full AudioProcessor can be exercised without loading a plugin binary.

add_executable(AdvancedEQTests
    TestMain.cpp
    TestHelpers.h
    FilterResponseTests.cpp
    ProcessorTests.cpp
    ConformanceTests.cpp
    SwitchingTests.cpp
    PhaseModeTests.cpp
    DecrampTests.cpp
    GraphGestureTests.cpp
    TrackLinkTests.cpp
    BandFeatureTests.cpp
    EqLinkTests.cpp
    EqMatchTests.cpp
)

target_compile_features(AdvancedEQTests PRIVATE cxx_std_20)

target_include_directories(AdvancedEQTests PRIVATE
    "${CMAKE_SOURCE_DIR}/source"
    $<TARGET_PROPERTY:AdvancedEQ,INCLUDE_DIRECTORIES>
)

target_compile_definitions(AdvancedEQTests PRIVATE
    $<TARGET_PROPERTY:AdvancedEQ,COMPILE_DEFINITIONS>
)

target_link_libraries(AdvancedEQTests PRIVATE AdvancedEQ pfs_test)

add_test(NAME AdvancedEQTests COMMAND AdvancedEQTests)

# Documentation screenshot host: opens the real editor in a window and runs the
# processor on a synthetic loop. Not a test; used by tools/capture_screenshots.sh.
add_executable(AdvancedEQDocShotHost DocShotHost.cpp)
target_include_directories(AdvancedEQDocShotHost PRIVATE
    $<TARGET_PROPERTY:AdvancedEQ,INCLUDE_DIRECTORIES>)
target_compile_definitions(AdvancedEQDocShotHost PRIVATE
    $<TARGET_PROPERTY:AdvancedEQ,COMPILE_DEFINITIONS>)
target_compile_features(AdvancedEQDocShotHost PRIVATE cxx_std_20)
target_link_libraries(AdvancedEQDocShotHost PRIVATE AdvancedEQ)
