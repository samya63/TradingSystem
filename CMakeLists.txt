cmake_minimum_required(VERSION 3.20)
project(TradingSystem LANGUAGES CXX)

set(CMAKE_CXX_EXTENSIONS OFF)

option(TRADING_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)
option(TRADING_ENABLE_ASAN "Enable AddressSanitizer" OFF)
option(TRADING_ENABLE_UBSAN "Enable UndefinedBehaviorSanitizer" OFF)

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
endif()
