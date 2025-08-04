#include <filesystem>
#include <iostream>
#include <fstream>
#include <string>
#include <iomanip>
#include <sstream>
#include <ctime>

#include "arrow/api.h"
#include "arrow/io/api.h"
#include "parquet/exception.h"
#include "parquet/arrow/reader.h"

#include "EngineCoreBase.h"
#include "Utilities.h"

namespace fs = std::filesystem;
using nblg::TimeStamp;
using FeatRow = nblg::engine::FeatRow;

const int NUM_COLUMN = 3;

/*
read1, read2, read3 are sample codes to read a parquet file

run generate_parquet.py before test
*/

arrow::Status read1(const std::string& path_to_file) {
    arrow::MemoryPool* pool = arrow::default_memory_pool();
    std::shared_ptr<arrow::io::RandomAccessFile> input;
    ARROW_ASSIGN_OR_RAISE(input, arrow::io::ReadableFile::Open(path_to_file));

    // Open Parquet file reader
    std::unique_ptr<parquet::arrow::FileReader> arrow_reader;
    ARROW_RETURN_NOT_OK(parquet::arrow::OpenFile(input, pool, &arrow_reader));

    // Read entire file as a single Arrow table
    std::shared_ptr<arrow::Table> table;
    ARROW_RETURN_NOT_OK(arrow_reader->ReadTable(&table));

    // print 3 rows
    std::cout << table->ToString();
    return arrow::Status::OK();
}

arrow::Status read2(const std::string& path_to_file) {
    arrow::MemoryPool* pool = arrow::default_memory_pool();

    // Configure general Parquet reader settings
    auto reader_properties = parquet::ReaderProperties(pool);
    reader_properties.set_buffer_size(4096 * 4);
    reader_properties.enable_buffered_stream();

    // Configure Arrow-specific Parquet reader settings
    auto arrow_reader_props = parquet::ArrowReaderProperties();
    arrow_reader_props.set_batch_size(1024);

    parquet::arrow::FileReaderBuilder reader_builder;
    ARROW_RETURN_NOT_OK(
        reader_builder.OpenFile(path_to_file, /*memory_map=*/false, reader_properties));
    reader_builder.memory_pool(pool);
    reader_builder.properties(arrow_reader_props);

    std::unique_ptr<parquet::arrow::FileReader> arrow_reader;
    ARROW_ASSIGN_OR_RAISE(arrow_reader, reader_builder.Build());

    std::shared_ptr<::arrow::RecordBatchReader> rb_reader;
    ARROW_RETURN_NOT_OK(arrow_reader->GetRecordBatchReader(&rb_reader));

    for (arrow::Result<std::shared_ptr<arrow::RecordBatch>> maybe_batch : *rb_reader) {
        // Operate on each batch...
        if (maybe_batch.ok()) {
            std::shared_ptr<arrow::RecordBatch> rb = maybe_batch.ValueOrDie();
            std::cout << "rb " << rb->ToString() << '\n';
        } else {
            std::cout << "err: " << maybe_batch.status() << '\n';
        }
    }
    return arrow::Status::OK();
}

arrow::Status read3(const std::string& path_to_file) {
    arrow::MemoryPool* pool = arrow::default_memory_pool();

    // Configure general Parquet reader settings
    auto reader_properties = parquet::ReaderProperties(pool);
    reader_properties.set_buffer_size(4096 * 4);
    reader_properties.enable_buffered_stream();

    // Configure Arrow-specific Parquet reader settings
    auto arrow_reader_props = parquet::ArrowReaderProperties();
    arrow_reader_props.set_batch_size(1);

    parquet::arrow::FileReaderBuilder reader_builder;
    ARROW_RETURN_NOT_OK(
        reader_builder.OpenFile(path_to_file, /*memory_map=*/false, reader_properties));
    reader_builder.memory_pool(pool);
    reader_builder.properties(arrow_reader_props);

    std::unique_ptr<parquet::arrow::FileReader> arrow_reader;
    ARROW_ASSIGN_OR_RAISE(arrow_reader, reader_builder.Build());

    std::shared_ptr<::arrow::RecordBatchReader> rb_reader;
    ARROW_RETURN_NOT_OK(arrow_reader->GetRecordBatchReader(&rb_reader));

    while (true) {
        std::shared_ptr<arrow::RecordBatch> batch;
        ARROW_RETURN_NOT_OK(rb_reader->ReadNext(&batch));
        if (!batch) {
            break;
        }
        std::cout << "rb " << batch->ToString() << '\n';
    }
    return arrow::Status::OK();
}

std::ostream& operator<<(std::ostream& os, const FeatRow& obj) {
  os << obj.ts << ' ';
  for (int i=0; i<NUM_COLUMN; ++i)
    os << obj.val[i] << ' ';
  return os;
}

TimeStamp timeStringToEpoch(const std::string& t) {  //
    int year = std::stoi(t.substr(0, 4)),
      mon = std::stoi(t.substr(5, 2)),
      day = std::stoi(t.substr(8, 2)),
      hour = std::stoi(t.substr(11, 2)),
      min = std::stoi(t.substr(14, 2)),
      sec = std::stoi(t.substr(17, 2)),
      SSS = std::stoi(t.substr(20, 3));
    return nblg::toEpochNanoseconds(year*10000 + mon*100 + day, hour*10000000 + min*100000 + sec*1000 + SSS);
}

void testReaderReal(const std::string& datetime) {
  std::string prefix = "/nas-1/ShareFolder/bb/data/features/sampled/FEATURE_GEN_BNF_OKX/", feature = "features.parquet";
  nblg::engine::FeatureReader::Config cfgBTC = {
    .prefix = prefix,
    .instr = "BTCUSDT.OKF",
    .filename = feature,
  };
  nblg::engine::FeatureReader btcFR(cfgBTC);
  nblg::engine::FeatRow res;

  TimeStamp ts;
  ts = timeStringToEpoch(datetime);
  std::cout << "ts=" << ts << std::endl;
  btcFR.onTimestamp(ts);
  std::cout << btcFR.read() << std::endl;
}

void testReader() {
  std::string filename = "xxx.parquet";

  std::string prefix = "../../data/", feature = "xxx.parquet";
  nblg::engine::FeatureReader::Config cfgBTC = {
    .prefix = prefix,
    .instr = "BTC",
    .filename = feature,
  }, cfgETH = {
    .prefix = prefix,
    .instr = "ETH",
    .filename = feature,
  };
  nblg::engine::FeatureReader btcFR(cfgBTC);
  nblg::engine::FeatureReader ethFR(cfgETH);
  nblg::engine::FeatRow res;

  TimeStamp ts;
  ts = timeStringToEpoch("2024-05-17T01:46:22.400") ;  //
  btcFR.onTimestamp(ts);
  std::cout << btcFR.read() << std::endl;

  ts = timeStringToEpoch("2024-05-17T04:46:22.400") ;
  ethFR.onTimestamp(ts);
  std::cout << ethFR.read() << std::endl;

  ts = timeStringToEpoch("2024-05-17T22:47:22.400") ;  //
  btcFR.onTimestamp(ts);
  std::cout << btcFR.read() << std::endl;

  ts = timeStringToEpoch("2024-05-17T23:46:22.400") ;
  ethFR.onTimestamp(ts);
  std::cout << ethFR.read() << std::endl;

  ts = timeStringToEpoch("2024-05-17T23:59:59.400") ;  //
  btcFR.onTimestamp(ts);
  std::cout << btcFR.read() << std::endl;

  ts = timeStringToEpoch("2024-05-18T00:00:00.400") ;  //
  btcFR.onTimestamp(ts);
  std::cout << btcFR.read() << std::endl;

  ts = timeStringToEpoch("2024-05-18T00:01:22.400") ;  //
  btcFR.onTimestamp(ts);
  std::cout << btcFR.read() << std::endl;

  ts = timeStringToEpoch("2024-05-18T01:46:22.400") ;
  ethFR.onTimestamp(ts);
  std::cout << ethFR.read() << std::endl;

  ts = timeStringToEpoch("2024-05-18T01:30:00.000") ;  //
  btcFR.onTimestamp(ts);
  std::cout << btcFR.read() << std::endl;

  ts = timeStringToEpoch("2024-05-18T01:30:00.400") ;
  ethFR.onTimestamp(ts);
  std::cout << ethFR.read() << std::endl;

  ts = timeStringToEpoch("2024-05-18T01:30:01.400") ;  //
  btcFR.onTimestamp(ts);
  std::cout << btcFR.read() << std::endl;

  ts = timeStringToEpoch("2024-05-18T01:31:01.400") ;  //
  btcFR.onTimestamp(ts);
  std::cout << btcFR.read() << std::endl;

  ts = timeStringToEpoch("2024-05-18T01:31:02.400") ;  //
  btcFR.onTimestamp(ts);
  std::cout << btcFR.read() << std::endl;

  ts = timeStringToEpoch("2024-05-18T23:30:01.400") ;  //
  btcFR.onTimestamp(ts);
  std::cout << btcFR.read() << std::endl;

  ts = timeStringToEpoch("2024-05-19T01:30:01.400") ;  //
  btcFR.onTimestamp(ts);
  std::cout << btcFR.read() << std::endl;

  ts = timeStringToEpoch("2024-05-19T21:30:01.400") ;  //
  btcFR.onTimestamp(ts);
  std::cout << btcFR.read() << std::endl;

  ts = timeStringToEpoch("2024-05-20T11:30:01.400") ;  //
  btcFR.onTimestamp(ts);
  std::cout << btcFR.read() << std::endl;

  ts = timeStringToEpoch("2024-05-20T19:30:01.400") ;  //
  btcFR.onTimestamp(ts);
  std::cout << btcFR.read() << std::endl;

  ts = timeStringToEpoch("2024-05-20T01:46:22.400") ;
  ethFR.onTimestamp(ts);
  std::cout << ethFR.read() << std::endl;

  ts = timeStringToEpoch("2024-05-22T19:30:01.400") ;  //
  btcFR.onTimestamp(ts);
  std::cout << btcFR.read() << std::endl;

  ts = timeStringToEpoch("2024-05-23T01:46:22.400") ;
  ethFR.onTimestamp(ts);
  std::cout << ethFR.read() << std::endl;
}

void testWriter() {
  nblg::InstrUniv iu;
  nblg::InstrId i0(0), i1(1);
  iu.add(i0, "BTCUSDT");
  iu.add(i1, "ETHUSDT");
  nblg::GlobalCounter om;
  nblg::logging::Logger* lg;
  nblg::engine::DataBuffer buffer;
  nblg::engine::DataBuffer buffer2;
  nblg::engine::DataBuffer buffer3;
  bool simMode = true;
  std::string sd = "2024-05-23";
  std::string ed = "2024-05-24";
  nblg::TradingStatusMgr tsm;
  nblg::engine::UniversalContext ctx(iu, tsm, om, lg, buffer, buffer2, buffer3, simMode, sd, ed);

  nblg::engine::FeatureWriter writer;
  writer.init(ctx);

  std::vector<std::string> i0fv {"i0_60s_f0", "i0_60s_f1", "i0_120s_f0", "i0_120s_f3"};
  writer.initFeatureMp(i0, i0fv);
  std::vector<std::string> i1fv {"i1_60s_f0", "i1_120s_f0", "i1_120s_f4"};
  writer.initFeatureMp(i1, i1fv);

  nblg::TimeStamp ts0 {1}, ts1 {10}, ts2 {100};
  writer.setValue(i0, ts0, "i0_60s_f0", 0.23);
  writer.setValue(i0, ts0, "i0_60s_f1", 1.23);
  writer.setValue(i0, ts0, "i0_120s_f0", 1.12001);
  writer.setValue(i0, ts0, "i0_120s_f3", 1.12023);
  writer.setValue(i1, ts0, "i1_60s_f0", 10.23);
  writer.setValue(i1, ts0, "i1_120s_f0", 11.23);
  writer.setValue(i1, ts0, "i1_120s_f4", 11.12001);
  writer.setValue(i0, ts1, "i0_60s_f0", 1.23);
  writer.setValue(i0, ts1, "i0_60s_f1", 2.23);
  writer.setValue(i0, ts1, "i0_120s_f0", 2.12001);
  writer.setValue(i0, ts1, "i0_120s_f3", 2.12023);
  writer.setValue(i1, ts1, "i1_60s_f0", 12.23);
  writer.setValue(i1, ts1, "i1_120s_f0", 12.23);
  writer.setValue(i1, ts1, "i1_120s_f4", 12.12001);
  // test ffill
  writer.setValue(i0, ts2, "i0_60s_f1", 3.23);
  writer.setValue(i1, ts2, "i1_120s_f0", 13.23);
  writer.setValue(i1, ts2, "i1_120s_f4", 13.12001);
  // test write last line
  writer.setExit();
}

int main(int argc, char* argv[]) {
  // testReader();
  // testWriter();
  std::string datetime = argv[1]; // 2024-11-25T00:30:41.400
  testReaderReal(datetime);
  return 0;
}

