add_executable(TestFeatureReaderWriter
  test_feature_reader_writer.cpp
)
target_include_directories(TestFeatureReaderWriter PUBLIC
  ${internal_include}
  ${arrow}/include
  ${CMAKE_SOURCE_DIR}
)
target_link_libraries(TestFeatureReaderWriter
  ${boost}/lib/libboost_date_time.so.1.64.0
  ${LIB_PARQUET}
  ${LIB_ARROW}
  ${LIB_ARROW_BUNDLE}
)


add_executable(TestDataSource
  test_datasource.cpp
  ${CMAKE_SOURCE_DIR}/MarketConnection/TestFutures/DataSource.cpp
  ${CMAKE_SOURCE_DIR}/MarketConnection/TestFutures/Gateway.cpp
  ${CMAKE_SOURCE_DIR}/MarketConnection/BinanceFutures/DataSource.cpp
  ${CMAKE_SOURCE_DIR}/MarketConnection/BinanceFutures/Gateway.cpp
  ${CMAKE_SOURCE_DIR}/MarketConnection/OKXFutures/DataSource.cpp
  ${CMAKE_SOURCE_DIR}/MarketConnection/OKXFutures/Gateway.cpp
  ${CMAKE_SOURCE_DIR}/MarketConnection/BitMartFutures/DataSource.cpp
  ${CMAKE_SOURCE_DIR}/MarketConnection/BitMartFutures/Gateway.cpp
  ${CMAKE_SOURCE_DIR}/MarketConnection/BybitFutures/DataSource.cpp
  ${CMAKE_SOURCE_DIR}/MarketConnection/BybitFutures/Gateway.cpp
  ${CMAKE_SOURCE_DIR}/CryptoLib/LwsClient.cpp
  ${CMAKE_SOURCE_DIR}/CryptoLib/Ed25519/Ed25519.cpp
  ${CMAKE_SOURCE_DIR}/CryptoLib/Ed25519/Sha512.cpp
  ${CMAKE_SOURCE_DIR}/CryptoLib/HmacSha256/HmacSha256.cpp
)
target_include_directories(TestDataSource PUBLIC
  ${boost}
  ${internal_include}
  ${arrow}/include
  ${libwebsockets}/include
  ${CMAKE_SOURCE_DIR}
)
target_link_libraries(TestDataSource PUBLIC
  ${boost}/lib/libboost_date_time.so.1.64.0
  ${LIB_LWS}
  ssl
  crypto
)
set_target_properties(TestDataSource PROPERTIES
  BUILD_RPATH "\$ORIGIN/lib"
  CMAKE_BUILD_WITH_INSTALL_RPATH TRUE
  CMAKE_SKIP_BUILD_RPATH FALSE
)


add_executable(TestGateway
  test_gateway.cpp
  ${CMAKE_SOURCE_DIR}/MarketConnection/TestFutures/DataSource.cpp
  ${CMAKE_SOURCE_DIR}/MarketConnection/TestFutures/Gateway.cpp
  ${CMAKE_SOURCE_DIR}/MarketConnection/BinanceFutures/DataSource.cpp
  ${CMAKE_SOURCE_DIR}/MarketConnection/BinanceFutures/Gateway.cpp
  ${CMAKE_SOURCE_DIR}/MarketConnection/OKXFutures/DataSource.cpp
  ${CMAKE_SOURCE_DIR}/MarketConnection/OKXFutures/Gateway.cpp
  ${CMAKE_SOURCE_DIR}/MarketConnection/BitMartFutures/DataSource.cpp
  ${CMAKE_SOURCE_DIR}/MarketConnection/BitMartFutures/Gateway.cpp
  ${CMAKE_SOURCE_DIR}/MarketConnection/BybitFutures/DataSource.cpp
  ${CMAKE_SOURCE_DIR}/MarketConnection/BybitFutures/Gateway.cpp
  ${CMAKE_SOURCE_DIR}/CryptoLib/LwsClient.cpp
  ${CMAKE_SOURCE_DIR}/CryptoLib/Ed25519/Ed25519.cpp
  ${CMAKE_SOURCE_DIR}/CryptoLib/Ed25519/Sha512.cpp
  ${CMAKE_SOURCE_DIR}/CryptoLib/HmacSha256/HmacSha256.cpp
)
target_include_directories(TestGateway PUBLIC
  ${boost}
  ${internal_include}
  ${arrow}/include
  ${libwebsockets}/include
  ${CMAKE_SOURCE_DIR}
)
target_link_libraries(TestGateway PUBLIC
  ${boost}/lib/libboost_date_time.so.1.64.0
  ${LIB_LWS}
  ssl
  crypto
)
set_target_properties(TestGateway PROPERTIES
  BUILD_RPATH "\$ORIGIN/lib"
  CMAKE_BUILD_WITH_INSTALL_RPATH TRUE
  CMAKE_SKIP_BUILD_RPATH FALSE
)

# Add a test and set the working directory
add_test(NAME TestFeatureReaderWriter COMMAND TestFeatureReaderWriter)
set_tests_properties(TestFeatureReaderWriter PROPERTIES WORKING_DIRECTORY ${CMAKE_BINARY_DIR}/tests)
set_tests_properties(TestFeatureReaderWriter PROPERTIES ENVIRONMENT
"LD_LIBRARY_PATH=$LD_LIBRARY_PATH:${CMAKE_BINARY_DIR}:/mnt/sda/NAS/ShareFolder/hft_sim_ops/nblg_release/libnblg/release_latest/:/mnt/sda/NAS/ShareFolder/bb/nblg_release/libnblg/release_latest/:/mnt/sda/NAS/Release/external/boost/v1.64.0/lib")
