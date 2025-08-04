#pragma once

#include <optional>
#include <memory>
#include <queue>

#include <arrow/api.h>
#include <arrow/io/api.h>
#include <parquet/arrow/reader.h>
#include <parquet/exception.h>
#include <parquet/stream_reader.h>

#include <boost/lockfree/spsc_queue.hpp>

#include "EngineCoreBase.h"
#include "Utilities.h"
#include "Simulation/utils.h"

namespace nblg {

namespace sim {

struct PQElem {
  int64_t ts;
  int id;  // handle index in vector<FileHandle>

  bool operator<(const PQElem &rhs) const {
    // For min-heap behavior, return true if this timestamp is greater than the rhs
    return ts > rhs.ts;
  }
};

/* when reading from file, keep its handlers such as arrow::FileReader */
struct FileHandle {
  std::unique_ptr<parquet::arrow::FileReader> fileReader;
  std::unique_ptr<arrow::RecordBatchReader> rbReader;
  std::shared_ptr<arrow::RecordBatch> batch;
  InstrId instrId;
  engine::DataType type;
  bool additional;
  int64_t latency;
  int idx {0};  // idx in batch
};

struct ReplayData {
  bool isAdditional = false;
  engine::Data data = engine::Data::getDefault();
};

class DataReplayer {
public:
  DataReplayer(const nblg::sim::Config& cfg, logging::Logger* lg, const InstrUniv& iu);
  void init();

  std::optional<ReplayData> get();

private:
  const nblg::sim::Config& cfg_;
  logging::Logger* logger_;
  const InstrUniv& instrUniv_;

  using InternalQ = boost::lockfree::spsc_queue<ReplayData, boost::lockfree::capacity<8192>>;
  InternalQ dataBuf_;

  std::chrono::system_clock::time_point day_;
  std::chrono::system_clock::time_point endDay_;
  // file handlers of history market data, parquet
  std::vector<FileHandle> vHandle_;
  // min heap
  std::priority_queue<PQElem> pq_;
  // the message to send out
  ReplayData msg_;
  // counter
  std::uint64_t nDepth_ = 0;
  std::uint64_t nTranx_ = 0;
  std::uint64_t nQuote_ = 0;

private:
  std::optional<ReplayData> load();

  void initDay();
  void initHandle(const std::string& date, const std::string& dir, const std::string& symbol, const std::string& file, bool addtional, int64_t latency);
  arrow::Status readReturnArrowStatus(const fs::path &path, FileHandle &fhd);
  std::optional<PQElem> updateHandle(FileHandle &fhd, int id);

  void getDepth(const FileHandle &fhd);
  void getTranx(const FileHandle &fhd);
  void getQuote(const FileHandle &fhd);

  // parquet data schema: column index

  enum class D_COL {
    TS = 0,
    SNAPSHOT = 1,
    SIDE = 2,
    PX = 3,
    QTY = 4,
  };

  enum class T_COL {
    TS = 0,
    SIDE = 1,
    PX = 2,
    QTY = 3,
  };

  enum class Q_COL {
    TS = 0,
    AQ = 1,
    APX = 2,
    BPX = 3,
    BQ = 4,
  };
};

} // end namespace sim

} // end namespace nblg
