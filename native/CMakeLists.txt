cmake_minimum_required(VERSION 3.20)
project(nikaido_native LANGUAGES CXX)

include(CTest)
include(cmake/NativeBuild.cmake)
include(FetchContent)

find_package(PkgConfig REQUIRED)
pkg_check_modules(MARIADB REQUIRED IMPORTED_TARGET libmariadb)
if(BUILD_TESTING)
    find_package(SQLite3 REQUIRED)
endif()

FetchContent_Declare(
    ormpp
    GIT_REPOSITORY https://github.com/qicosmos/ormpp.git
    GIT_TAG c5a63f5bb5ccae8740754d4c744815876ff7656f
    GIT_SHALLOW FALSE
)
FetchContent_GetProperties(ormpp)
if(NOT ormpp_POPULATED)
    FetchContent_Populate(ormpp)
endif()

set(NIKAIDO_NATIVE_OUTPUT_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/output")
file(MAKE_DIRECTORY "${NIKAIDO_NATIVE_OUTPUT_DIRECTORY}")

if(NOT DEFINED NIKAIDO_FFI_LIBRARY)
    set(
        NIKAIDO_FFI_LIBRARY
        "${NIKAIDO_NATIVE_OUTPUT_DIRECTORY}/${CMAKE_SHARED_LIBRARY_PREFIX}nikaido_backtest_engine${CMAKE_SHARED_LIBRARY_SUFFIX}"
    )
endif()

configure_file(
    platform/ffi/include/nikaido_native_ffi.h.in
    "${NIKAIDO_NATIVE_OUTPUT_DIRECTORY}/nikaido_native_ffi.h"
    @ONLY
)

add_library(
    nikaido_native
    SHARED
    api/src/api.cpp
    api/src/dispatcher.cpp
    platform/ffi/src/nikaido_native.cpp
    modules/backtest/Action/BacktestAction.cpp
    modules/backtest/Repository/BacktestDataRepository.cpp
    modules/backtest/Process/CapitalAccounting.cpp
    modules/backtest/Process/CandleCapacity.cpp
    modules/backtest/Process/CashFlowAmount.cpp
    modules/backtest/Process/CashFlowEligibility.cpp
    modules/backtest/Process/BacktestRuntime.cpp
    modules/backtest/Process/DynamicSlippage.cpp
    modules/backtest/Process/EntryFillAccounting.cpp
    modules/backtest/Process/EntryNotionalDays.cpp
    modules/backtest/Process/ExcursionExtremes.cpp
    modules/backtest/Process/ExitFillAccounting.cpp
    modules/backtest/Process/EntryPreparation.cpp
    modules/backtest/Process/IntrabarSimulation.cpp
    modules/backtest/Process/OrderExecution.cpp
    modules/backtest/Process/PartialFill.cpp
    modules/backtest/Process/PortfolioEventOrdering.cpp
    modules/backtest/Process/RandomSlippage.cpp
    modules/backtest/Process/RealizedProfitLoss.cpp
    modules/backtest/Process/SlippagePrice.cpp
    modules/backtest/Process/TradeCosts.cpp
    modules/backtest/Process/TradeCostTotals.cpp
    modules/events-runner/Process/EventsRunner.cpp
    modules/evaluation/Process/MonteCarlo.cpp
    modules/evaluation/Action/EvaluationAction.cpp
    ../src/main.cpp
    ../src/Strategy/FixedPoint.cpp
    ../src/Strategy/Indicators.cpp
    ../src/Strategy/RiskSizing.cpp
    ../src/Strategy/ffi.cpp
)
target_compile_features(nikaido_native PRIVATE cxx_std_23)
target_include_directories(nikaido_native
    PUBLIC platform/ffi/include
    PRIVATE
        api/include
        platform/ffi/include
        "${CMAKE_CURRENT_SOURCE_DIR}"
        "${CMAKE_CURRENT_SOURCE_DIR}/third-party/cpp-linq/include"
        "${CMAKE_CURRENT_SOURCE_DIR}/../src"
)
target_include_directories(nikaido_native SYSTEM PRIVATE
    "${ormpp_SOURCE_DIR}"
    "${ormpp_SOURCE_DIR}/ormpp"
)
target_compile_definitions(nikaido_native PRIVATE ORMPP_ENABLE_MYSQL ORMPP_ENABLE_SQLITE3)
target_link_libraries(nikaido_native PRIVATE PkgConfig::MARIADB)
nikaido_configure_cpp_target(nikaido_native)
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    target_compile_options(nikaido_native PRIVATE -fvisibility=hidden)
endif()
set_target_properties(nikaido_native PROPERTIES
    OUTPUT_NAME nikaido_backtest_engine
    LIBRARY_OUTPUT_DIRECTORY "${NIKAIDO_NATIVE_OUTPUT_DIRECTORY}"
)

if(BUILD_TESTING)
    add_executable(
        nikaido_api_tests
        api/tests/api_tests.cpp
    )
    nikaido_configure_cpp_target(nikaido_api_tests)
    if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
        target_compile_options(nikaido_api_tests PRIVATE -UNDEBUG)
    endif()
    target_include_directories(nikaido_api_tests
        PRIVATE
            api/include
            platform/ffi/include
    )
    target_link_libraries(nikaido_api_tests PRIVATE nikaido_native)
    add_test(NAME nikaido_api_tests COMMAND nikaido_api_tests)

    add_executable(
        nikaido_backtest_api_integration_tests
        modules/backtest/tests/backtest_api_integration_tests.cpp
    )
    nikaido_configure_cpp_target(nikaido_backtest_api_integration_tests)
    if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
        target_compile_options(nikaido_backtest_api_integration_tests PRIVATE -UNDEBUG)
    endif()
    target_include_directories(nikaido_backtest_api_integration_tests
        PRIVATE
            api/include
            platform/ffi/include
    )
    target_link_libraries(nikaido_backtest_api_integration_tests PRIVATE nikaido_native)
    add_test(
        NAME nikaido_backtest_api_integration_tests
        COMMAND nikaido_backtest_api_integration_tests
    )

    add_executable(
        nikaido_backtest_repository_tests
        modules/backtest/tests/backtest_data_repository_tests.cpp
        modules/backtest/Repository/BacktestDataRepository.cpp
    )
    nikaido_configure_cpp_target(nikaido_backtest_repository_tests)
    if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
        target_compile_options(nikaido_backtest_repository_tests PRIVATE -UNDEBUG)
    endif()
    target_compile_definitions(nikaido_backtest_repository_tests
        PRIVATE
            ORMPP_ENABLE_MYSQL
            ORMPP_ENABLE_SQLITE3
            NIKAIDO_ENABLE_SQLITE_REPOSITORY_TESTS
    )
    target_include_directories(nikaido_backtest_repository_tests
        PRIVATE
            api/include
            platform/ffi/include
            "${CMAKE_CURRENT_SOURCE_DIR}"
    )
    target_include_directories(nikaido_backtest_repository_tests SYSTEM
        PRIVATE
            "${ormpp_SOURCE_DIR}"
            "${ormpp_SOURCE_DIR}/ormpp"
    )
    target_link_libraries(nikaido_backtest_repository_tests
        PRIVATE PkgConfig::MARIADB SQLite::SQLite3
    )
    add_test(
        NAME nikaido_backtest_repository_tests
        COMMAND nikaido_backtest_repository_tests
    )

    add_executable(
        nikaido_native_ffi_tests
        platform/ffi/tests/native_ffi_tests.cpp
        ../src/main.cpp
        ../src/Strategy/FixedPoint.cpp
        ../src/Strategy/Indicators.cpp
        ../src/Strategy/RiskSizing.cpp
        modules/events-runner/Process/EventsRunner.cpp
    )
    nikaido_configure_cpp_target(nikaido_native_ffi_tests)
    target_include_directories(nikaido_native_ffi_tests
        PRIVATE
            api/include
            platform/ffi/include
            "${CMAKE_CURRENT_SOURCE_DIR}"
            "${CMAKE_CURRENT_SOURCE_DIR}/../src"
    )
    target_link_libraries(nikaido_native_ffi_tests PRIVATE nikaido_native)
    add_test(NAME nikaido_native_ffi_tests COMMAND nikaido_native_ffi_tests)

    add_executable(
        nikaido_native_runtime_tests
        platform/ffi/tests/native_runtime_tests.cpp
    )
    nikaido_configure_cpp_target(nikaido_native_runtime_tests)
    if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
        target_compile_options(nikaido_native_runtime_tests PRIVATE -UNDEBUG)
    endif()
    target_include_directories(nikaido_native_runtime_tests
        PRIVATE platform/ffi/include
    )
    target_link_libraries(nikaido_native_runtime_tests PRIVATE nikaido_native)
    add_test(NAME nikaido_native_runtime_tests COMMAND nikaido_native_runtime_tests)

    add_executable(
        nikaido_backtest_tests
        modules/backtest/tests/backtest_execution_tests.cpp
        modules/backtest/Process/CapitalAccounting.cpp
        modules/backtest/Process/CandleCapacity.cpp
        modules/backtest/Process/CashFlowAmount.cpp
        modules/backtest/Process/CashFlowEligibility.cpp
        modules/backtest/Process/DynamicSlippage.cpp
        modules/backtest/Process/EntryFillAccounting.cpp
        modules/backtest/Process/EntryNotionalDays.cpp
        modules/backtest/Process/ExcursionExtremes.cpp
        modules/backtest/Process/ExitFillAccounting.cpp
        modules/backtest/Process/EntryPreparation.cpp
        modules/backtest/Process/IntrabarSimulation.cpp
        modules/backtest/Process/OrderExecution.cpp
        modules/backtest/Process/PartialFill.cpp
        modules/backtest/Process/PortfolioEventOrdering.cpp
        modules/backtest/Process/RandomSlippage.cpp
        modules/backtest/Process/RealizedProfitLoss.cpp
        modules/backtest/Process/SlippagePrice.cpp
        modules/backtest/Process/TradeCosts.cpp
        modules/backtest/Process/TradeCostTotals.cpp
    )
    nikaido_configure_cpp_target(nikaido_backtest_tests)
    target_include_directories(nikaido_backtest_tests
        PRIVATE
            platform/ffi/include
            "${CMAKE_CURRENT_SOURCE_DIR}/third-party/cpp-linq/include"
            "${CMAKE_CURRENT_SOURCE_DIR}"
    )
    add_test(NAME nikaido_backtest_tests COMMAND nikaido_backtest_tests)

    add_executable(
        nikaido_evaluation_tests
        modules/evaluation/tests/monte_carlo_tests.cpp
        modules/evaluation/Process/MonteCarlo.cpp
    )
    nikaido_configure_cpp_target(nikaido_evaluation_tests)
    target_include_directories(nikaido_evaluation_tests
        PRIVATE
            platform/ffi/include
            "${CMAKE_CURRENT_SOURCE_DIR}"
    )
    add_test(NAME nikaido_evaluation_tests COMMAND nikaido_evaluation_tests)

    add_executable(
        nikaido_events_runner_tests
        modules/events-runner/tests/events_runner_tests.cpp
        modules/events-runner/Process/EventsRunner.cpp
        ../src/main.cpp
        ../src/Strategy/FixedPoint.cpp
        ../src/Strategy/Indicators.cpp
        ../src/Strategy/RiskSizing.cpp
    )
    nikaido_configure_cpp_target(nikaido_events_runner_tests)
    target_include_directories(nikaido_events_runner_tests
        PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}"
            "${CMAKE_CURRENT_SOURCE_DIR}/../src"
    )
    add_test(NAME nikaido_events_runner_tests COMMAND nikaido_events_runner_tests)
endif()
