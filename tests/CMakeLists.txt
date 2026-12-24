# Each test compiles the code under test itself, with its settings file in the
# build directory, so that no test can touch the machine's own.
function(awcc_test name)
  add_executable(${name} ${name}.cpp ${ARGN})
  target_include_directories(${name} PRIVATE ${PROJECT_SOURCE_DIR}/include)
  target_compile_definitions(
    ${name}
    PRIVATE AWCC_CONFIG_PATH="${CMAKE_CURRENT_BINARY_DIR}/${name}.json")
  target_link_libraries(${name} PRIVATE loguru::loguru
                                        nlohmann_json::nlohmann_json)
  add_test(NAME ${name} COMMAND ${name})
endfunction()

awcc_test(settings_test ${PROJECT_SOURCE_DIR}/src/Settings.cpp)
awcc_test(fan_curve_test ${PROJECT_SOURCE_DIR}/src/FanCurve.cpp
          ${PROJECT_SOURCE_DIR}/src/Settings.cpp)
