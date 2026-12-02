qt_add_executable(VehicleVideoSourcesTest
    VehicleVideoSourcesTest.cc
    ../../src/VideoManager/VehicleVideoSources.cc
)
target_include_directories(VehicleVideoSourcesTest PRIVATE ../../src/VideoManager)
target_link_libraries(VehicleVideoSourcesTest PRIVATE Qt6::Network Qt6::Test)
add_test(NAME VehicleVideoSourcesTest COMMAND VehicleVideoSourcesTest)
add_dependencies(check VehicleVideoSourcesTest)
