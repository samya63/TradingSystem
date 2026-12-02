cmake_minimum_required(VERSION 3.20)
project(TradingSystem LANGUAGES CXX)

set(CMAKE_CXX_EXTENSIONS OFF)

include(CheckCXXSourceCompiles)
check_cxx_source_compiles("int main() { __int128 value = 0; return static_cast<int>(value); }"
    TRADING_HAS_INT128)
if(NOT TRADING_HAS_INT128)
    message(FATAL_ERROR "TradingSystem requires a C++20 compiler with __int128 support on the target.")
endif()

option(TRADING_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)
option(TRADING_ENABLE_ASAN "Enable AddressSanitizer" OFF)
option(TRADING_ENABLE_UBSAN "Enable UndefinedBehaviorSanitizer" OFF)
option(TRADING_BUILD_PYTHON "Build the trading_core Python extension" OFF)

function(trading_enable_warnings target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4)
        if(TRADING_WARNINGS_AS_ERRORS)
            target_compile_options(${target} PRIVATE /WX)
        endif()
    elseif(CMAKE_CXX_COMPILER_ID MATCHES "^(GNU|Clang|AppleClang)$")
        target_compile_options(${target} PRIVATE -Wall -Wextra)
        if(TRADING_WARNINGS_AS_ERRORS)
            target_compile_options(${target} PRIVATE -Werror)
        endif()
    endif()
endfunction()

add_library(trading_core STATIC
    src/exchange.cpp
    src/market_data.cpp
    src/matching_engine.cpp
    src/order_manager.cpp
    src/orderbook.cpp
    src/portfolio.cpp
    src/risk_manager.cpp
    src/trading_gateway.cpp
)
target_compile_features(trading_core PUBLIC cxx_std_20)
target_include_directories(trading_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
set_target_properties(trading_core PROPERTIES POSITION_INDEPENDENT_CODE ON)
trading_enable_warnings(trading_core)

if(TRADING_ENABLE_ASAN OR TRADING_ENABLE_UBSAN)
    if(MSVC OR NOT CMAKE_CXX_COMPILER_ID MATCHES "^(GNU|Clang|AppleClang)$")
        message(FATAL_ERROR "The sanitizer options require a GNU-style GCC or Clang toolchain.")
    endif()

    set(sanitizers)
    if(TRADING_ENABLE_ASAN)
        list(APPEND sanitizers address)
    endif()
    if(TRADING_ENABLE_UBSAN)
        list(APPEND sanitizers undefined)
    endif()
    list(JOIN sanitizers "," sanitizer_list)
    list(JOIN sanitizers "_" sanitizer_key)
    set(sanitizer_flag "-fsanitize=${sanitizer_list}")

    include(CheckCXXCompilerFlag)
    include(CMakePushCheckState)
    cmake_push_check_state(RESET)
    set(CMAKE_REQUIRED_LINK_OPTIONS "${sanitizer_flag}")
    set(sanitizer_check "TRADING_SUPPORTS_SANITIZERS_${sanitizer_key}")
    check_cxx_compiler_flag("${sanitizer_flag}" ${sanitizer_check})
    cmake_pop_check_state()
    if(NOT ${sanitizer_check})
        message(FATAL_ERROR
            "The selected compiler cannot compile and link with ${sanitizer_flag}. "
            "Use a toolchain with the requested sanitizer runtimes.")
    endif()

    target_compile_options(trading_core PUBLIC "${sanitizer_flag}" -fno-omit-frame-pointer)
    target_link_options(trading_core INTERFACE "${sanitizer_flag}")
    if(TRADING_ENABLE_UBSAN)
        target_compile_options(trading_core PUBLIC -fno-sanitize-recover=undefined)
    endif()
endif()

if(TRADING_BUILD_PYTHON)
    find_package(Python 3.10 REQUIRED COMPONENTS Interpreter Development.Module)
    set(PYBIND11_FINDPYTHON ON)
    if(NOT pybind11_DIR)
        execute_process(
            COMMAND "${Python_EXECUTABLE}" -c "import pybind11; print(pybind11.get_cmake_dir())"
            RESULT_VARIABLE pybind11_result
            OUTPUT_VARIABLE pybind11_cmake_dir
            OUTPUT_STRIP_TRAILING_WHITESPACE
            ERROR_QUIET
        )
        if(pybind11_result STREQUAL "0" AND
           EXISTS "${pybind11_cmake_dir}/pybind11Config.cmake")
            set(pybind11_DIR "${pybind11_cmake_dir}")
        endif()
    endif()
    find_package(pybind11 CONFIG REQUIRED)

    pybind11_add_module(trading_core_python MODULE bindings/trading_core.cpp)
    set_target_properties(trading_core_python PROPERTIES OUTPUT_NAME trading_core)
    target_link_libraries(trading_core_python PRIVATE trading_core)
    trading_enable_warnings(trading_core_python)
endif()

include(CTest)
if(BUILD_TESTING)
    function(trading_add_test suite)
        add_executable(${suite} "tests/${suite}.cpp")
        target_link_libraries(${suite} PRIVATE trading_core)
        trading_enable_warnings(${suite})

        # These suites use assert for their checks, including in optimized builds.
        if(MSVC)
            target_compile_options(${suite} PRIVATE /UNDEBUG)
        else()
            target_compile_options(${suite} PRIVATE -UNDEBUG)
        endif()

        add_test(NAME ${suite} COMMAND ${suite})
    endfunction()

    trading_add_test(test_exchange)
    trading_add_test(test_market_data)
    trading_add_test(test_matching_engine)
    trading_add_test(test_order_manager)
    trading_add_test(test_orderbook)
    trading_add_test(test_portfolio)
    trading_add_test(test_risk_manager)
    trading_add_test(test_trading_gateway)

    if(TRADING_BUILD_PYTHON)
        add_test(NAME test_python_integration
            COMMAND "${CMAKE_COMMAND}" -E env
                "PYTHONPATH=$<TARGET_FILE_DIR:trading_core_python>"
                "${Python_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_python_integration.py")
    endif()
endif()
