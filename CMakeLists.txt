cmake_minimum_required (VERSION 3.5)
project(cpp_nblg)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

set(build_type "Debug")
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  message(STATUS "Setting build type to '${build_type}' as none was specified.")
  set(CMAKE_BUILD_TYPE "${build_type}" CACHE STRING "Choose the type of build." FORCE)
endif()
message("type=" ${CMAKE_BUILD_TYPE})

add_compile_options("$<$<CONFIG:Release>:-O3;-march=native>")
add_compile_options("$<$<CONFIG:Debug>:-g;-O0>")
#add_compile_options(-fvisibility=hidden -fvisibility-inlines-hidden -Wall -Wextra -Werror)

#add_compile_options(-Wreturn-type -msse4 -msha)
#add_compile_options(-Wreturn-type -msse4 -msha -pg)
#add_compile_options(-pg)


add_compile_options(-Wreturn-type -msse4 -msha)


# for gprof
# add_compile_options(-pg)
# add_link_options(-pg)

# Add an option to enable or disable the feature
option(BENCHMARK_LATENCY_ENABLED "Benchmark tick2engine, tick2order latency" OFF)

#cmake_policy(SET CMP0069 NEW)
#include(CheckIPOSupported)
#check_ipo_supported()

set(SN_BRANCH master)
set(SN_TAG 1.0)
set(EXTERNAL_ROOT /mnt/sda/NAS/Release/external)
set(boost ${EXTERNAL_ROOT}/legacy/boost_1_64_0)
# set(jsoncpp ${EXTERNAL_ROOT}/jsoncpp/v1.9.1)
# set(spdlog ${EXTERNAL_ROOT}/spdlog)
# set(tinyaes ${EXTERNAL_ROOT}/tinyaes/v1.0.0)
# set(redis_hiredis ${EXTERNAL_ROOT}/redis/hiredis/0.13.3)
# set(shennong_data_common /mnt/sda/NAS/Release/shennong/common/${SN_BRANCH}/${SN_TAG})
# set(shennong_gateway /mnt/sda/NAS/Release/shennong/gateway/${SN_BRANCH}/${SN_TAG})
# set(shennong_trading /mnt/sda/NAS/Release/shennong/trading/${SN_BRANCH}/${SN_TAG})

set(internal_include ${CMAKE_SOURCE_DIR}/include)
set(arrow ${CMAKE_SOURCE_DIR}/include/arrow)
set(libwebsockets ${CMAKE_SOURCE_DIR}/include/libwebsockets)
set(HFT_SIM_OPS_LIB "/mnt/sda/NAS/ShareFolder/hft_sim_ops/lib")

find_library(LIB_PARQUET libparquet.a REQUIRED HINTS ${HFT_SIM_OPS_LIB})
find_library(LIB_ARROW libarrow.a REQUIRED HINTS ${HFT_SIM_OPS_LIB})
find_library(LIB_ARROW_BUNDLE libarrow_bundled_dependencies.a REQUIRED HINTS ${HFT_SIM_OPS_LIB})
find_library(LIB_LWS libwebsockets.a REQUIRED HINTS ${HFT_SIM_OPS_LIB})

##################################################################################################
add_executable(NblgCryptoProd
  NblgCryptoProd.cpp
  MarketConnection/TestFutures/DataSource.cpp
  MarketConnection/TestFutures/Gateway.cpp
  MarketConnection/BinanceFutures/DataSource.cpp
  MarketConnection/BinanceFutures/Gateway.cpp
  MarketConnection/OKXFutures/DataSource.cpp
  MarketConnection/OKXFutures/Gateway.cpp
  MarketConnection/BitMartFutures/DataSource.cpp
  MarketConnection/BitMartFutures/Gateway.cpp
  MarketConnection/BybitFutures/DataSource.cpp
  MarketConnection/BybitFutures/Gateway.cpp
  CryptoLib/LwsClient.cpp
  CryptoLib/Ed25519/Ed25519.cpp
  CryptoLib/Ed25519/Sha512.cpp
  CryptoLib/HmacSha256/HmacSha256.cpp

)

target_include_directories(NblgCryptoProd PUBLIC
  ${boost}
  ${internal_include}
  ${arrow}/include
  ${libwebsockets}/include
  ${CMAKE_SOURCE_DIR}
)

target_link_libraries(NblgCryptoProd
  ${boost}/lib/libboost_date_time.so.1.64.0
  ${LIB_LWS}
  ssl
  crypto
  ${LIB_PARQUET}
  ${LIB_ARROW}
  ${LIB_ARROW_BUNDLE}
# libstdc++.so.6
  stdc++
)

if(BENCHMARK_LATENCY_ENABLED)
  target_compile_definitions(NblgCryptoProd PRIVATE BENCHMARK_LATENCY_ENABLED)
endif()

target_compile_options(NblgCryptoProd PRIVATE -msse4 -msha) 
#set_property(TARGET NblgCryptoProd PROPERTY INTERPROCEDURAL_OPTIMIZATION TRUE)
set_target_properties(NblgCryptoProd PROPERTIES
  BUILD_RPATH "\$ORIGIN/lib"
  CMAKE_BUILD_WITH_INSTALL_RPATH TRUE
  CMAKE_SKIP_BUILD_RPATH FALSE
)
target_link_options(NblgCryptoProd PRIVATE -rdynamic)


##################################################################################################
add_executable(NblgCryptoSim
  Simulation/DataReplayer.cpp
  Simulation/NblgCryptoSim.cpp
  Simulation/BaseMatchEngine.cpp
)

target_include_directories(NblgCryptoSim PUBLIC
  ${boost}
  ${internal_include}
  ${arrow}/include
  ${CMAKE_SOURCE_DIR}
)

target_link_libraries(NblgCryptoSim PUBLIC
  ${boost}/lib/libboost_date_time.so.1.64.0
  ${LIB_PARQUET}
  ${LIB_ARROW}
  ${LIB_ARROW_BUNDLE}
)
target_link_options(NblgCryptoSim PRIVATE -rdynamic)

##################################################################################################
# add_library(shennong_trading_strategy_hft_crypto SHARED
#   BBCrypto.cpp
#   MarketConnection/BinanceFutures/DataSource.cpp
#   MarketConnection/BinanceFutures/Gateway.cpp
#   CryptoLib/LwsClient.cpp
#   CryptoLib/Ed25519/Ed25519.cpp
#   CryptoLib/Ed25519/Sha512.cpp
#   CryptoLib/HmacSha256/HmacSha256.cpp
# )

# target_include_directories(shennong_trading_strategy_hft_crypto PUBLIC
#   ${boost}
#   ${jsoncpp}/include
#   ${spdlog}/include
#   ${tinyaes}/include
#   ${shennong_data_common}/include
#   ${shennong_gateway}/include
#   ${shennong_trading}/include
#   ${arrow}/include
#   ${libwebsockets}/include
#   ${CMAKE_SOURCE_DIR}
# )

# target_link_libraries(shennong_trading_strategy_hft_crypto
#   ${jsoncpp}/lib/libjsoncpp.a
#   ${boost}/lib/libboost_date_time.so.1.64.0
#   ${LIB_LWS}
#   ssl
#   crypto
#   ${LIB_PARQUET}
#   ${LIB_ARROW}
#   ${LIB_ARROW_BUNDLE}
# )

# if(BENCHMARK_LATENCY_ENABLED)
#   target_compile_definitions(shennong_trading_strategy_hft_crypto PRIVATE BENCHMARK_LATENCY_ENABLED)
# endif()

# target_compile_definitions(shennong_trading_strategy_hft_crypto PRIVATE USE_SHENNONG)
# target_compile_options(shennong_trading_strategy_hft_crypto PRIVATE -msse4 -msha -w)
# #set_property(TARGET shennong_trading_strategy_hft_crypto PROPERTY INTERPROCEDURAL_OPTIMIZATION TRUE)
# target_link_options(shennong_trading_strategy_hft_crypto PUBLIC -static-libgcc -static-libstdc++ -Wl,--enable-new-dtags -Wl,--no-as-needed)


##################################################################################################
# shennong_trading_strategy_hft_crypto_sim
# add_library(shennong_trading_strategy_hft_crypto_sim SHARED
#   BBCrypto.cpp
#   MarketConnection/BinanceFutures/DataSource.cpp
#   MarketConnection/BinanceFutures/Gateway.cpp
#   MarketConnection/OKXFutures/DataSource.cpp
#   MarketConnection/OKXFutures/Gateway.cpp
#   MarketConnection/BitMartFutures/DataSource.cpp
#   MarketConnection/BitMartFutures/Gateway.cpp
#   MarketConnection/BybitFutures/DataSource.cpp
#   MarketConnection/BybitFutures/Gateway.cpp
#   CryptoLib/LwsClient.cpp
#   CryptoLib/Ed25519/Ed25519.cpp
#   CryptoLib/Ed25519/Sha512.cpp
#   CryptoLib/HmacSha256/HmacSha256.cpp
# )

# target_include_directories(shennong_trading_strategy_hft_crypto_sim PUBLIC
#   ${boost}
#   ${jsoncpp}/include
#   ${spdlog}/include
#   ${tinyaes}/include
#   ${shennong_data_common}/include
#   ${shennong_gateway}/include
#   ${shennong_trading}/include
#   ${arrow}/include
#   ${libwebsockets}/include
#   ${CMAKE_SOURCE_DIR}
# )

# target_link_libraries(shennong_trading_strategy_hft_crypto_sim PUBLIC
#   ${jsoncpp}/lib/libjsoncpp.a
#   ${boost}/lib/libboost_date_time.so.1.64.0
#   ${LIB_LWS}
#   ssl
#   ${LIB_PARQUET}
#   ${LIB_ARROW}
#   ${LIB_ARROW_BUNDLE}
# )

# target_compile_definitions(shennong_trading_strategy_hft_crypto_sim PRIVATE SIM_MODE_ENABLED USE_SHENNONG)
# target_compile_options(shennong_trading_strategy_hft_crypto_sim PRIVATE -msse4 -msha) 
# target_link_options(shennong_trading_strategy_hft_crypto_sim PUBLIC -static-libgcc -static-libstdc++ -Wl,--enable-new-dtags -Wl,--no-as-needed)


##################################################################################################
option(BUILD_TESTS "Build the tests" OFF)

add_link_options(-pg)

if(BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()

