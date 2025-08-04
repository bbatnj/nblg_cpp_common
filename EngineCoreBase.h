#pragma once

#include <chrono>
#include <filesystem>

#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>
#include <time.h>  // gmtime_r

#include <boost/lockfree/queue.hpp>
#include <boost/lockfree/spsc_queue.hpp>


#include <arrow/api.h>
#include <arrow/io/api.h>
#include <arrow/io/file.h>
#include <arrow/util/type_fwd.h>
#include <parquet/exception.h>
#include <parquet/arrow/reader.h>
#include <parquet/arrow/writer.h>
#include <parquet/stream_reader.h>
#include <parquet/stream_writer.h>



#include "InstrUniv.h"
#include "LogMgr.h"
#include "MPSCQueue.h"
#include "Utilities.h"


using parquet::WriterProperties;
using parquet::ParquetVersion;
using parquet::ParquetDataPageVersion;
using arrow::Compression;

namespace fs = std::filesystem;

namespace nblg {
namespace engine {

enum class DataType {
  INVALID     = 0,
  ToB         = 1 << 0,
  Print       = 1 << 1,
  BookDepth   = 1 << 2,
  Pos         = 1 << 3,
  OrderUpdate = 1 << 4,
};

struct Data { //RH:TODO fix me for memory/cache line alignment
  DataType type;
  union  {
    ToB toB;
    Print print;
    BookDepth bookDepth;
    Pos pos;
    OrderUpdate orderUpdate;
  };

#ifdef BENCHMARK_LATENCY_ENABLED
  TimeStamp recvTime;
  TimeStamp bufferTime;
#endif

  static Data fromOrderUpdate(const OrderUpdate& ou ) {
    return Data {
      .type = DataType::OrderUpdate,
      .orderUpdate = ou};
  }

  static Data fromPos(const Pos& pos) {
    return Data {
      .type = DataType::Pos,
      .pos = pos };
  }

  bool isOrderUpdate() const {
    return type == engine::DataType::OrderUpdate;
  }

  bool isPosUpdate() const {
    return type == engine::DataType::Pos;
  }

  bool isMDU() const {
    return type != engine::DataType::Pos && type != engine::DataType::OrderUpdate;
  }

  static Data getDefault() {
    return Data{.type = DataType::INVALID};
  }

  std::string toStr() {
    switch (type) {
    case DataType::BookDepth:
      return bookDepth.toStr();
    case DataType::Print:
      return print.toStr();
    case DataType::ToB:
      return toB.toStr();
    case DataType::OrderUpdate:
      return orderUpdate.toStr();
    case DataType::Pos:
      return pos.toStr();
    default:
      return std::string("invalid");
    }
  }

  TimeStamp getTs() const {
    switch (type) {
      case DataType::BookDepth:
        return bookDepth.ts;
      case DataType::Print:
        return print.ts;
      case DataType::ToB:
        return toB.ts;
      case DataType::OrderUpdate:
        return orderUpdate.ts;
      case DataType::Pos:
        return pos.ts;
      default:
        return 0;
    }
  }

  void adjTs(TimeStamp delta) {
    switch (type) {
      case DataType::BookDepth:
        bookDepth.ts += delta;
        return;
      case DataType::Print:
        print.ts += delta;;
        return;
      case DataType::ToB:
        toB.ts += delta;
        return;
      case DataType::OrderUpdate:
        orderUpdate.ts += delta;;
        return;
      case DataType::Pos:
        pos.ts += delta;;
        return;
      default:
        return;
    }
  }

  bool operator > (const Data& rhs) const {
    auto lhsTs = this->getTs();
    auto rhsTs = rhs.getTs();
    return lhsTs > rhsTs;
  }

};

using DataBuffer = SIMRBuffer<Data>;

struct UniversalContext {
  const InstrUniv& instrUniv;
  //const EngineUniv& engineUniv;
  const TradingStatusMgr& tradingStatusMgr;
  GlobalCounter& orderIdMgr;
  nblg::logging::Logger* logger;
  DataBuffer& marketDataQ;
  DataBuffer& orderUpdateQ;
  DataBuffer& additionalQ;
  std::string startDate;
  std::string endDate;

  UniversalContext(const InstrUniv& iu, const TradingStatusMgr& tsm, GlobalCounter& om, nblg::logging::Logger* lg, 
    DataBuffer& MDBuffer, DataBuffer& OUBuffer, DataBuffer& ABuffer,
    bool mode, const std::string& sd, const std::string& ed)
        : instrUniv(iu), tradingStatusMgr(tsm), orderIdMgr(om), logger(lg), marketDataQ(MDBuffer), 
          orderUpdateQ(OUBuffer), additionalQ(ABuffer),
          startDate(sd), endDate(ed) {}

  nblg::logging::Logger* getLogger() {
    return logger;
  }
};

using UCTX = UniversalContext;

using namespace std::chrono;

constexpr int ArrowBatchSizeDefault = 1024 * 128;
constexpr int FeatureColumnMaxSize = 512;

struct FeatRow {
  TimeStamp ts = 0;
  double val[FeatureColumnMaxSize];

  FeatRow() {
    std::fill_n(val, FeatureColumnMaxSize, NAN);
  }
};


class InstrFeatureWriter {
public:
  InstrFeatureWriter(const std::string& symbol, const std::string& path, const std::string& startDate, const std::string& endDate)
  : symbol_(symbol), pathPrefix_(path), startDate_(startDate), endDate_(endDate) {
    pFeatureNameMp_ = std::make_unique<K2V11<int, std::string>>();
  }

  void initFeatureMp(const std::vector<std::string>& featureNames) {
    for (auto& featureName : featureNames)
      pFeatureNameMp_->add(nCol_++, featureName);
  }

  void setValue(TimeStamp ts, const std::string& featureName, double value) {
    if (row_.ts != ts) {
      if (row_.ts) writeRow();
      row_.ts = ts;
    }
    // ffill automatically
    row_.val[pFeatureNameMp_->v2k(featureName)] = value;
  }

  void setExit() {
    writeRow();
    // outFile_->Close();  // manually close would result file size = 4
  }

private:
  void writeRow() {
    if_unlikely (rowCnt_ == 0) {
      auto status = initFile();
      if (!status.ok())
        throw std::runtime_error("error in InstrFeatureWriter: " + status.ToString());
    }
    os_ << row_.ts;
    for (unsigned i=0; i<nCol_; ++i) {
      os_ << row_.val[i];
    }
    os_ << parquet::EndRow;
    ++rowCnt_;
    // control row_group_size
  }

  arrow::Status initFile() {
    std::string fileName = fmt::format("{}_{}_{}.parquet", symbol_, startDate_, endDate_);
    fs::path path { pathPrefix_ };
    path.append(fileName);
    PARQUET_ASSIGN_OR_THROW(outFile_, arrow::io::FileOutputStream::Open(path));

    // arrow has misleading doc
    std::shared_ptr<WriterProperties> props = WriterProperties::Builder()
      .max_row_group_length(ArrowBatchSizeDefault)  // default size is 512MB
      ->compression(Compression::GZIP)
      ->build();

    // GPT fails many times on how to create parquet schema with nano timestamp
    auto parquet_schema = createParquetSchema();
    os_ = parquet::StreamWriter(parquet::ParquetFileWriter::Open(outFile_, parquet_schema, props));
    return arrow::Status::OK();
  }

  std::shared_ptr<parquet::schema::GroupNode> createParquetSchema() {
    using parquet::schema::GroupNode;
    using parquet::schema::NodePtr;
    using parquet::schema::PrimitiveNode;
    using parquet::LogicalType;

    parquet::schema::NodeVector fields;

    // Add a timestamp field
    fields.push_back(PrimitiveNode::Make("timestamp", parquet::Repetition::REQUIRED, parquet::Type::INT64, parquet::ConvertedType::INT_64));

    for (unsigned i = 0; i < nCol_; ++i) {
      fields.push_back(PrimitiveNode::Make(pFeatureNameMp_->k2v(i), parquet::Repetition::REQUIRED, parquet::Type::DOUBLE));
    }

    return std::static_pointer_cast<GroupNode>(
        GroupNode::Make("schema", parquet::Repetition::REQUIRED, fields));
  }

  std::string symbol_;
  std::string pathPrefix_;
  std::string startDate_;
  std::string endDate_;
  std::unique_ptr<K2V11<int, std::string>> pFeatureNameMp_;
  unsigned nCol_ {0};
  FeatRow row_;
  uint64_t rowCnt_ {0};
  std::shared_ptr<arrow::io::FileOutputStream> outFile_;
  parquet::StreamWriter os_;
};

/*
  call initFeatureMp() before setValue()
*/
class FeatureWriter {
public:
  void init(const UCTX& ctx) {
    for (unsigned i=0; i<ctx.instrUniv.getAllByKey().size(); ++i) {
      InstrId id(i);
      vWriter_.emplace_back(ctx.instrUniv.k2v(id), "", ctx.startDate, ctx.endDate);
    }
  }

  void initFeatureMp(InstrId id, const std::vector<std::string>& featureNames) {
    auto& writer = vWriter_[id.toInt()];
    writer.initFeatureMp(featureNames);
  }

  void setValue(InstrId id, TimeStamp ts, const std::string& featureName, double value) {
    auto& writer = vWriter_[id.toInt()];
    writer.setValue(ts, featureName, value);
  }

  void setExit() {
    for (auto& writer : vWriter_)
      writer.setExit();
  }

private:
  std::vector<InstrFeatureWriter> vWriter_;
};

class FeatureReader {
public:
  struct Config {
    std::string prefix;
    std::string instr;
    std::string filename;
    int batchSize = ArrowBatchSizeDefault;
    int bufferSize = 0;
    TimeStamp latencyNs = 0;  // nanoseconds
  };

  // public interface
  explicit FeatureReader(const Config& cfg): cfg_(cfg) {
    if (cfg_.filename.find(".parquet") == std::string::npos)
      throw std::runtime_error("file should be a parquet.");
    columnName2idx_.reserve(1024);
  }

  int getIndex(const std::string& columnName) const {
    return columnName2idx_.at(columnName);
  }

  const FeatRow& read() const {
    return cachedRow_;
  }

  // query_ts: nanoseconds
  // two layers of batch: date, then parquet's row_group
  void onTimestamp(TimeStamp query_ts) {
    TimeStamp t = query_ts - cfg_.latencyNs;

    if_unlikely(!ready_) {
      ready_ = true;
      // update rbReader_
      auto tp = time_point<system_clock, nanoseconds>(nanoseconds(t));
      file_tt_ = system_clock::to_time_t(tp);
      fs::path path = getFilePath(file_tt_);
      if (!fs::exists(path))
        throw std::runtime_error(path.string() + " not found!");
      readFrom(path);
    }

    // move index
    while (std::static_pointer_cast<arrow::Int64Array>(batch_->column(0))->Value(currIdxInBatch_) < t) {
      ++currIdxInBatch_;
      if (currIdxInBatch_ == batch_->num_rows()) {
        // cache batch tail to lastRow
        lastBatchTailRow_ = getValue();
        // try next batch
        std::shared_ptr<arrow::RecordBatch> nextBatch;
        auto status = rbReader_->ReadNext(&nextBatch);
        if (!status.ok()) {
          throw std::runtime_error("Failed to read batch: " + status.ToString());
        }
        if (nextBatch) {
          batch_ = nextBatch;
          currIdxInBatch_ = 0;
        } else { // eof, there is not next batch, try next day
          std::time_t file_tt_next_day = file_tt_ + 24 * 60 * 60;
          fs::path path = getFilePath(file_tt_next_day);
          if_likely(fs::exists(path)) {
            file_tt_ = file_tt_next_day;
            readFrom(path);
          } else {  // rare
            --currIdxInBatch_;
            cachedRow_ = lastBatchTailRow_;
            return;
          }
        }
      }
    }
    cachedRow_ = getValue();
  }


  const auto& getColumnName2Idx() const {
    return columnName2idx_;
  }

private:
  fs::path getFilePath(std::time_t tt) {
    fs::path path = fs::path(cfg_.prefix) / fs::path(cfg_.instr);
    // Convert time_t to tm
    // std::gmtime is not thread-safe, change to std::chrono::year_month_day when bumping to c++20
    struct tm buf;
    gmtime_r(&tt, &buf); // buf is expressed in UTC
    path.append(std::to_string(buf.tm_year + 1900));
    path.append(fmt::format("{:02}", buf.tm_mon + 1));
    path.append(fmt::format("{:02}", buf.tm_mday));
    path.append(cfg_.filename);
    /*
    Get file path in this way requires prefix/symbol/2024/06/14/feature.parquet
    contains UTC 2024-06-14 00:00:00 ~ 2024-06-14 23:59:59
    */
    return path;
  }

  arrow::Status readReturnArrowStatus(const fs::path& path) {
    std::shared_ptr<arrow::io::ReadableFile> infile;
    PARQUET_ASSIGN_OR_THROW(infile, arrow::io::ReadableFile::Open(path));
    // Initialize Arrow's memory pool
    arrow::MemoryPool* pool = arrow::default_memory_pool();
    auto reader_properties = parquet::ReaderProperties(pool);
    if (cfg_.bufferSize == 0) {
      reader_properties.disable_buffered_stream();
    } else {
      reader_properties.enable_buffered_stream();
      reader_properties.set_buffer_size(cfg_.bufferSize);
    }

    // Configure Arrow-specific Parquet reader settings
    auto arrow_reader_props = parquet::ArrowReaderProperties();
    arrow_reader_props.set_batch_size(cfg_.batchSize);

    parquet::arrow::FileReaderBuilder reader_builder;
    ARROW_RETURN_NOT_OK(reader_builder.OpenFile(path, /*memory_map=*/false, reader_properties));
    reader_builder.memory_pool(pool);
    reader_builder.properties(arrow_reader_props);

    // Create a Parquet file reader
    ARROW_ASSIGN_OR_RAISE(fileReader_, reader_builder.Build());
    // https://github.com/apache/arrow/issues/41339#issuecomment-2075762401
    // NOTE we should keep both fileReader_ and rbReader_

    // Get the schema
    std::shared_ptr<arrow::Schema> schema;
    ARROW_RETURN_NOT_OK(fileReader_->GetSchema(&schema));

    // Get column names
    if (num_columns_ == 0) {
      num_columns_ = schema->num_fields();
      if (num_columns_ > FeatureColumnMaxSize + 1) {
        throw std::runtime_error("feature file contains too many columns.");
      }
      // init columnName2idx_
      for (int i = 0; i < num_columns_; ++i) {
        columnName2idx_.emplace(schema->field(i)->name(), i);
        if (i) { // other columns: float
          auto field_type = schema->field(i)->type();
          if (field_type->id() != arrow::Type::FLOAT)
            throw std::runtime_error("feature columns should be float, rather than " + field_type->ToString());
        } else { // column 0 ts
          auto field_type = std::dynamic_pointer_cast<arrow::TimestampType>(schema->field(i)->type());
          if (!field_type)
            throw std::runtime_error("column 0 is not a timestamp type.");
          auto expected = arrow::timestamp(arrow::TimeUnit::NANO, field_type->timezone());
          if (!schema->field(i)->type()->Equals(expected))
            throw std::runtime_error("column 0 ts should be datetime64[ns]");
        }
      }
    } else if (schema->num_fields() != num_columns_) {
      // shall we enforce consistency?
      throw std::runtime_error("feature file number of columns not consistent.");
    }

    ARROW_RETURN_NOT_OK(fileReader_->GetRecordBatchReader(&rbReader_));
    // update batch and currIdx
    ARROW_RETURN_NOT_OK(rbReader_->ReadNext(&batch_));
    currIdxInBatch_ = 0;
    return arrow::Status::OK();
  }

  void readFrom(const fs::path& path) {
    // arrow convention: return status
    auto status = readReturnArrowStatus(path);
    if (!status.ok()) {
      throw std::runtime_error("Err in readFrom\n" + status.ToString());
    }
  }

  FeatRow getValue() const {
    if_unlikely(!ready_)
      throw std::runtime_error("feature reader not ready.");

    if_likely(currIdxInBatch_) {
      auto lastIdx = currIdxInBatch_ - 1;
      FeatRow row;
      row.ts = std::static_pointer_cast<arrow::Int64Array>(batch_->column(0))->Value(lastIdx);
      for (int j = 1; j < num_columns_; ++j) {
        const auto valueIndex = j - 1;
        row.val[valueIndex] = std::static_pointer_cast<arrow::FloatArray>(batch_->column(j))->Value(lastIdx);
      }
      return row;
    } else {
      return lastBatchTailRow_;
    }
  }

  std::unique_ptr<parquet::arrow::FileReader> fileReader_;
  std::unique_ptr<arrow::RecordBatchReader> rbReader_;
  std::shared_ptr<arrow::RecordBatch> batch_;
  FeatRow lastBatchTailRow_;
  FeatRow cachedRow_;
  int currIdxInBatch_ = 0; // moving index in batch_
  std::time_t file_tt_;

  bool ready_ {false};
  std::unordered_map<std::string, int> columnName2idx_;
  int num_columns_ {0};
  mutable std::vector<std::string> columnNames_;
  Config cfg_;
};


class EngineCoreBase {
public:
  EngineCoreBase(const UCTX &ctx, EngineId id)
  : ctx_(ctx), engineId_(id), orderIdMgr_(ctx.orderIdMgr),
  univ_(ctx.instrUniv), pMarketDataReader_(ctx.marketDataQ.getReader()),
  pOrderUpdateReader_(ctx.orderUpdateQ.getReader()),
  pAdditionalReader_(ctx.additionalQ.getReader()),
  tradingStatusMgr_(ctx.tradingStatusMgr), logger_(ctx.logger) {}

  void setOrderWriter(std::unique_ptr<OrderQueue::Writer>&& pWriter) {
    pOrderWriter_ = std::move(pWriter);
  }

  //!!!!!!! this can be called from another thread !!!!!!!!!!!!!!!!
  virtual void onEngineUpdateThreadSafe(const EngineParamUpdate value) {
  }

  // each EC may read feature files for multiple symbols
//  void addFeatureReader(const FeatureReader::Config& cfg) {
//    instr2FeatureReader_.push_back(FeatureReader(cfg));
//  }

  virtual ~EngineCoreBase() = default;

  void runProd() {
    Data temp{.type = DataType::INVALID};
    // forever loop unless setExit() is called
    while (likely(!shallExit_)) {
      bool valid = tradingStatusMgr_.isMarketOpen();
      if (unlikely(!valid)) //RH: TODO fix me!, if market is not open, we should STILL process pos Update
        continue;
      while (likely(pMarketDataReader_->read(temp) || pOrderUpdateReader_->read(temp))) {
        onData(temp);
      }
      // all current data in buffer processed
      onProcessed();
    }
    onExit(); // all done
  }

  void runProdWithAdditional() {
    Data temp{.type = DataType::INVALID};
    // forever loop unless setExit() is called
    while (likely(!shallExit_)) {
      bool valid = tradingStatusMgr_.isMarketOpen();
      if (unlikely(!valid)) //RH: TODO fix me!, if market is not open, we should STILL process pos Update
        continue;
      bool hasNewData = true;
      while (hasNewData) {
        hasNewData = false;
        if (pAdditionalReader_->read(temp)) {
          onData(temp);
          hasNewData = true;
        }
        if (pMarketDataReader_->read(temp)) {
          onData(temp);
          hasNewData = true;
        }
        if (pOrderUpdateReader_->read(temp)) {
          onData(temp);
          hasNewData = true;
        }
      }
      // all current data in buffer processed
      onProcessed();
    }
    onExit();  // all done
  }

  void runInSim() {
    Data data{.type = DataType::INVALID};

    // in sim mode both MD and OrderUpdate are written into data Q
    while (pMarketDataReader_->read(data)) {
      onData(data);
    }
    onProcessed();
  }

  void setExit() {
    shallExit_ = true;
    featureWriter_.setExit();
  }

  bool shallExit() const {
    return shallExit_;
  }

  const TradingStatusMgr& loadTradingStatus() const {
    return tradingStatusMgr_;
  }

  EngineId getEngineId() const {
    return engineId_;
  }

  OrderQueue::Writer& getOrderWriter() const {
    return *pOrderWriter_;
  }

protected:

  void onData(const Data& data) {
    switch (data.type) {
    case DataType::INVALID:
      break;
    case DataType::ToB:
      process(data.toB);
      break;
    case DataType::Print:
      process(data.print);
      break;
    case DataType::BookDepth:
      process(data.bookDepth);
      break;
    case DataType::Pos:
      process(data.pos);
      break;
    case DataType::OrderUpdate:
      process(data.orderUpdate);
      break;
    }
  }

  virtual void onProcessed() {}
  virtual void process(const ToB& tob) {}
  virtual void process(const Print& print) {}
  virtual void process(const BookDepth& bookDepth) {}
  virtual void process(const Pos& pos) {}
  virtual void process(const OrderUpdate& orderUpdate) {}

  const UCTX& ctx_;
  EngineId engineId_;
  const GlobalCounter& orderIdMgr_;
  const InstrUniv& univ_;
  std::unique_ptr<DataBuffer::Reader> pMarketDataReader_;
  std::unique_ptr<DataBuffer::Reader> pOrderUpdateReader_;
  std::unique_ptr<DataBuffer::Reader> pAdditionalReader_;
  std::unique_ptr<OrderQueue::Writer> pOrderWriter_;
  //std::vector<FeatureReader> instr2FeatureReader_;
  FeatureWriter featureWriter_;

  const TradingStatusMgr& tradingStatusMgr_;
  std::atomic<bool> shallExit_ = false;

  //shennong::logging::Logger &logger_;
  nblg::logging::Logger* logger_;

  virtual void onExit() {}
};

static constexpr int ENGINE_VERSION = 20240205;

} //end namespace engine
} //end namespace nblg
