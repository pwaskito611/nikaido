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

FetchContent_Declare(
    simdjson
    GIT_REPOSITORY https://github.com/simdjson/simdjson.git
    GIT_TAG v3.12.3
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(simdjson)
set_target_properties(simdjson PROPERTIES POSITION_INDEPENDENT_CODE ON)

set(NIKAIDO_NATIVE_OUTPUT_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/output")
file(MAKE_DIRECTORY "${NIKAIDO_NATIVE_OUTPUT_DIRECTORY}")
if(NOT DEFINED NIKAIDO_ENGINE_OUTPUT_DIRECTORY)
    set(NIKAIDO_ENGINE_OUTPUT_DIRECTORY "${NIKAIDO_NATIVE_OUTPUT_DIRECTORY}")
endif()
if(NOT DEFINED NIKAIDO_STRATEGY_OUTPUT_DIRECTORY)
    set(NIKAIDO_STRATEGY_OUTPUT_DIRECTORY "${NIKAIDO_NATIVE_OUTPUT_DIRECTORY}")
endif()

add_library(
    nikaido_native
    SHARED
    api/src/api.cpp
    api/src/dispatcher.cpp
    platform/ffi/src/nikaido_native.cpp
    modules/backtest/Action/RunBacktestAction.cpp
    modules/backtest/Action/RunDatabaseBacktestAction.cpp
    modules/backtest/Repository/BacktestDataRepository.cpp
    modules/backtest/Repository/BacktestResultRepository.cpp
    modules/backtest/Process/CapitalAccounting.cpp
    modules/backtest/Process/CandleCapacity.cpp
    modules/backtest/Process/CashFlowAmount.cpp
    modules/backtest/Process/CashFlowEligibility.cpp
    modules/backtest/Process/BacktestRuntime.cpp
    modules/backtest/Process/BacktestResultSerializer.cpp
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
    modules/evaluation/Process/MonteCarlo.cpp
    modules/evaluation/Process/PerformanceMetrics.cpp
    modules/evaluation/Process/FluctuationStressMetrics.cpp
    modules/evaluation/Process/OverallEvaluation.cpp
    modules/evaluation/Process/PersistedEvaluationPage.cpp
    modules/evaluation/Process/SpreadStress.cpp
    modules/evaluation/Action/RunMonteCarloAction.cpp
    modules/evaluation/Action/LoadResultsAction.cpp
    modules/evaluation/Action/CalculatePerformanceMetricsAction.cpp
    modules/evaluation/Action/CalculatePersistedPairMetricsAction.cpp
    modules/evaluation/Action/RunPersistedMonteCarloAction.cpp
    modules/evaluation/Action/RunPersistedOverallMonteCarloAction.cpp
    modules/evaluation/Action/BuildSessionEvaluationPageAction.cpp
    modules/evaluation/Action/CalculateSessionStressMetricsAction.cpp
    modules/evaluation/Action/CalculateSessionSpreadStressAction.cpp
    modules/evaluation/Action/CalculatePersistedStressMetricsAction.cpp
    modules/evaluation/Action/CombinePersistedOverallEvaluationAction.cpp
    modules/evaluation/Action/CalculatePersistedSpreadStressAction.cpp
    modules/evaluation/Action/LoadPersistedEvaluationPageAction.cpp
    modules/evaluation/Repository/EvaluationResultRepository.cpp
    platform/strategy/StrategyPlugin.cpp
)
target_compile_features(nikaido_native PRIVATE cxx_std_23)
target_include_directories(nikaido_native
    PUBLIC platform/ffi/include
    PRIVATE
        api/include
        platform/ffi/include
        platform/strategy/include
        "${CMAKE_CURRENT_SOURCE_DIR}"
        "${CMAKE_CURRENT_SOURCE_DIR}/third-party/cpp-linq/include"
        "${CMAKE_CURRENT_SOURCE_DIR}/../src"
)
target_include_directories(nikaido_native SYSTEM PRIVATE
    "${ormpp_SOURCE_DIR}"
    "${ormpp_SOURCE_DIR}/ormpp"
)
target_compile_definitions(nikaido_native PRIVATE ORMPP_ENABLE_MYSQL ORMPP_ENABLE_SQLITE3)
target_link_libraries(
    nikaido_native
    PRIVATE
        PkgConfig::MARIADB
        simdjson::simdjson
)
target_compile_definitions(
    nikaido_native
    PRIVATE
    NIKAIDO_DEFAULT_STRATEGY_LIBRARY="${NIKAIDO_STRATEGY_OUTPUT_DIRECTORY}/${CMAKE_SHARED_LIBRARY_PREFIX}nikaido_strategy_builtin${CMAKE_SHARED_LIBRARY_SUFFIX}"
)
if(CMAKE_DL_LIBS)
    target_link_libraries(nikaido_native PRIVATE ${CMAKE_DL_LIBS})
endif()
nikaido_configure_cpp_target(nikaido_native)
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    target_compile_options(nikaido_native PRIVATE -fvisibility=hidden)
endif()
set_target_properties(nikaido_native PROPERTIES
    OUTPUT_NAME nikaido_backtest_engine
    LIBRARY_OUTPUT_DIRECTORY "${NIKAIDO_NATIVE_OUTPUT_DIRECTORY}"
)

add_library(
    nikaido_strategy_builtin
    SHARED
    ../src/main.cpp
    ../src/Strategy/FixedPoint.cpp
    ../src/Strategy/Indicators.cpp
    ../src/Strategy/RiskSizing.cpp
    ../src/Strategy/ffi.cpp
    ../src/Strategy/plugin.cpp
)
target_compile_features(nikaido_strategy_builtin PRIVATE cxx_std_23)
target_include_directories(nikaido_strategy_builtin PRIVATE
    platform/ffi/include
    platform/strategy/include
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/../src"
    "${CMAKE_CURRENT_SOURCE_DIR}/third-party/cpp-linq/include"
)
nikaido_configure_cpp_target(nikaido_strategy_builtin)
if(UNIX AND NOT APPLE)
    target_link_options(nikaido_strategy_builtin PRIVATE "-Wl,-Bsymbolic")
endif()
set_target_properties(nikaido_strategy_builtin PROPERTIES
    OUTPUT_NAME nikaido_strategy_builtin
    LIBRARY_OUTPUT_DIRECTORY "${NIKAIDO_STRATEGY_OUTPUT_DIRECTORY}"
    RUNTIME_OUTPUT_DIRECTORY "${NIKAIDO_STRATEGY_OUTPUT_DIRECTORY}"
)
add_dependencies(nikaido_native nikaido_strategy_builtin)

add_executable(
    nikaido_engine
    engine/main.cpp
    engine/EvaluationApi.cpp
    modules/backtest/Process/BacktestResultSerializer.cpp
)
target_compile_features(nikaido_engine PRIVATE cxx_std_23)
target_include_directories(nikaido_engine PRIVATE
    api/include
    platform/ffi/include
    platform/strategy/include
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${ormpp_SOURCE_DIR}"
    "${ormpp_SOURCE_DIR}/ormpp"
)
target_link_libraries(nikaido_engine PRIVATE nikaido_native)
add_dependencies(nikaido_engine nikaido_strategy_builtin)
nikaido_configure_cpp_target(nikaido_engine)
set_target_properties(nikaido_engine PROPERTIES
    OUTPUT_NAME nikaido-engine
    RUNTIME_OUTPUT_DIRECTORY "${NIKAIDO_ENGINE_OUTPUT_DIRECTORY}"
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

    add_library(
        nikaido_strategy_context_test_plugin
        SHARED
        modules/backtest/tests/strategy_context_test_plugin.cpp
    )
    target_compile_features(nikaido_strategy_context_test_plugin PRIVATE cxx_std_23)
    target_include_directories(nikaido_strategy_context_test_plugin PRIVATE
        platform/ffi/include
        platform/strategy/include
    )
    nikaido_configure_cpp_target(nikaido_strategy_context_test_plugin)

    add_executable(
        nikaido_strategy_context_tests
        modules/backtest/tests/strategy_context_tests.cpp
    )
    nikaido_configure_cpp_target(nikaido_strategy_context_tests)
    if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
        target_compile_options(nikaido_strategy_context_tests PRIVATE -UNDEBUG)
    endif()
    target_include_directories(nikaido_strategy_context_tests PRIVATE
        api/include
        platform/ffi/include
    )
    target_compile_definitions(nikaido_strategy_context_tests PRIVATE
        NIKAIDO_CONTEXT_TEST_PLUGIN_PATH="$<TARGET_FILE:nikaido_strategy_context_test_plugin>"
    )
    target_link_libraries(nikaido_strategy_context_tests
        PRIVATE nikaido_native nikaido_strategy_context_test_plugin
    )
    add_dependencies(nikaido_strategy_context_tests
        nikaido_strategy_context_test_plugin
    )
    add_test(NAME nikaido_strategy_context_tests COMMAND nikaido_strategy_context_tests)

    add_executable(
        nikaido_backtest_result_serializer_tests
        modules/backtest/tests/backtest_result_serializer_tests.cpp
        modules/backtest/Process/BacktestResultSerializer.cpp
    )
    nikaido_configure_cpp_target(nikaido_backtest_result_serializer_tests)
    if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
        target_compile_options(nikaido_backtest_result_serializer_tests PRIVATE -UNDEBUG)
    endif()
    target_include_directories(nikaido_backtest_result_serializer_tests
        PRIVATE
            api/include
            platform/ffi/include
            "${CMAKE_CURRENT_SOURCE_DIR}"
    )
    target_include_directories(nikaido_backtest_result_serializer_tests SYSTEM
        PRIVATE
            "${ormpp_SOURCE_DIR}"
            "${ormpp_SOURCE_DIR}/ormpp"
    )
    add_test(
        NAME nikaido_backtest_result_serializer_tests
        COMMAND nikaido_backtest_result_serializer_tests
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
        modules/evaluation/Process/PerformanceMetrics.cpp
        modules/evaluation/Process/FluctuationStressMetrics.cpp
        modules/evaluation/Process/OverallEvaluation.cpp
        modules/evaluation/Process/PersistedEvaluationPage.cpp
        modules/evaluation/Process/SpreadStress.cpp
    )
    nikaido_configure_cpp_target(nikaido_evaluation_tests)
    if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
        target_compile_options(nikaido_evaluation_tests PRIVATE -UNDEBUG)
    endif()
    target_include_directories(nikaido_evaluation_tests
        PRIVATE
            platform/ffi/include
            "${CMAKE_CURRENT_SOURCE_DIR}"
    )
    target_include_directories(nikaido_evaluation_tests SYSTEM PRIVATE
        "${ormpp_SOURCE_DIR}"
        "${ormpp_SOURCE_DIR}/ormpp"
    )
    target_link_libraries(
        nikaido_evaluation_tests
        PRIVATE simdjson::simdjson
    )
    add_test(NAME nikaido_evaluation_tests COMMAND nikaido_evaluation_tests)

    add_executable(
        nikaido_overall_evaluation_tests
        modules/evaluation/tests/overall_evaluation_tests.cpp
        modules/evaluation/Process/OverallEvaluation.cpp
        modules/evaluation/Process/MonteCarlo.cpp
        modules/evaluation/Process/PerformanceMetrics.cpp
    )
    nikaido_configure_cpp_target(nikaido_overall_evaluation_tests)
    if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
        target_compile_options(nikaido_overall_evaluation_tests PRIVATE -UNDEBUG)
    endif()
    target_include_directories(nikaido_overall_evaluation_tests
        PRIVATE
            platform/ffi/include
            "${CMAKE_CURRENT_SOURCE_DIR}"
    )
    target_include_directories(nikaido_overall_evaluation_tests SYSTEM PRIVATE
        "${ormpp_SOURCE_DIR}"
        "${ormpp_SOURCE_DIR}/ormpp"
    )
    target_link_libraries(
        nikaido_overall_evaluation_tests
        PRIVATE simdjson::simdjson
    )
    add_test(
        NAME nikaido_overall_evaluation_tests
        COMMAND nikaido_overall_evaluation_tests
    )

    add_executable(
        nikaido_persisted_evaluation_page_tests
        modules/evaluation/tests/persisted_evaluation_page_tests.cpp
        modules/evaluation/Process/PersistedEvaluationPage.cpp
        modules/evaluation/Process/PerformanceMetrics.cpp
    )
    nikaido_configure_cpp_target(nikaido_persisted_evaluation_page_tests)
    if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
        target_compile_options(nikaido_persisted_evaluation_page_tests PRIVATE -UNDEBUG)
    endif()
    target_include_directories(nikaido_persisted_evaluation_page_tests
        PRIVATE
            platform/ffi/include
            "${CMAKE_CURRENT_SOURCE_DIR}"
    )
    target_include_directories(nikaido_persisted_evaluation_page_tests SYSTEM
        PRIVATE
            "${ormpp_SOURCE_DIR}"
            "${ormpp_SOURCE_DIR}/ormpp"
    )
    target_link_libraries(
        nikaido_persisted_evaluation_page_tests
        PRIVATE simdjson::simdjson
    )
    add_test(
        NAME nikaido_persisted_evaluation_page_tests
        COMMAND nikaido_persisted_evaluation_page_tests
    )

    add_executable(
        nikaido_evaluation_repository_tests
        modules/evaluation/tests/evaluation_result_repository_tests.cpp
        modules/evaluation/Repository/EvaluationResultRepository.cpp
        modules/evaluation/Process/PerformanceMetrics.cpp
        modules/evaluation/Process/FluctuationStressMetrics.cpp
        modules/evaluation/Process/SpreadStress.cpp
    )
    nikaido_configure_cpp_target(nikaido_evaluation_repository_tests)
    if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
        target_compile_options(nikaido_evaluation_repository_tests PRIVATE -UNDEBUG)
    endif()
    target_compile_definitions(nikaido_evaluation_repository_tests
        PRIVATE
            ORMPP_ENABLE_MYSQL
            ORMPP_ENABLE_SQLITE3
            NIKAIDO_ENABLE_SQLITE_REPOSITORY_TESTS
    )
    target_include_directories(nikaido_evaluation_repository_tests
        PRIVATE
            platform/ffi/include
            "${CMAKE_CURRENT_SOURCE_DIR}"
    )
    target_include_directories(nikaido_evaluation_repository_tests SYSTEM
        PRIVATE
            "${ormpp_SOURCE_DIR}"
            "${ormpp_SOURCE_DIR}/ormpp"
    )
    target_link_libraries(nikaido_evaluation_repository_tests
        PRIVATE PkgConfig::MARIADB SQLite::SQLite3 simdjson::simdjson
    )
    add_test(
        NAME nikaido_evaluation_repository_tests
        COMMAND nikaido_evaluation_repository_tests
    )

endif()
