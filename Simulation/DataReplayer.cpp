#include <optional>

#include "Simulation/DataReplayer.h"
#include "Simulation/utils.h"

namespace nblg {

namespace sim {

DataReplayer::DataReplayer(const Config& cfg, logging::Logger* lg, const InstrUniv& iu)
    : cfg_(cfg), logger_(lg), instrUniv_(iu) {
  day_ = StringToTimePoint(cfg_.startDate);
  endDay_ = StringToTimePoint(cfg_.endDate);
}

void DataReplayer::init() {
  initDay();
  if (cfg_.useThreadLoading) {
    std::thread th([this] () {
      while (true) {
        auto data = load();
        if (!data.has_value()) [[unlikely]] break; // replayer all data end
        while (!dataBuf_.push(data.value())) { // keep pushing
          ;
        }
      }
    });
    th.detach();
  }
}

std::optional<ReplayData> DataReplayer::load() {
  if_unlikely(pq_.empty()) { // current day end
    auto date = TimePointToString(day_);
    LOG_INFO("replay {} done", date);
    day_ += std::chrono::hours(24);
    if (day_ > endDay_) { // replayer all data end
      return {};
    } else { // a new day
      initDay();
    }
  }
  //
  auto &top = pq_.top();
  // store data in msg_
  auto &hd = vHandle_[top.id];
  switch (hd.type) {
    case engine::DataType::BookDepth:
      getDepth(hd);
      break;
    case engine::DataType::Print:
      getTranx(hd);
      break;
    case engine::DataType::ToB:
      getQuote(hd);
      break;
    default:
      throw std::runtime_error("replayByMergeSort: unexpected data type.");
  }
  // insert new element into pq
  auto elem = updateHandle(hd, top.id);
  pq_.pop();
  if (elem.has_value()) {
    pq_.push(std::move(elem.value()));
  }
  return {msg_};
}

std::optional<ReplayData> DataReplayer::get() {
  if (cfg_.useThreadLoading) {
    ReplayData data;
    if (dataBuf_.pop(data)) {
      return {data};
    } else {
      return {};
    }
  } else {
    return load();
  }
}

void DataReplayer::initDay() {
  auto date = TimePointToString(day_);
  LOG_INFO("replay {}", date);

  vHandle_.clear();
  // put all files handles of all symbols into vector
  for (const auto &symbolCfg : cfg_.symbols) {
    for (const auto &filename : cfg_.dataTypes) {
      initHandle(date, cfg_.dataDir, symbolCfg.name, filename, false, 0); // additional = false, latency = 0
    }
  }
  // put additional files handles
  for (const auto& ds : cfg_.additional) {
    for (const auto& sym : ds.symbols) {
      for (const auto& dt : ds.dataTypes) {
        initHandle(date, ds.dataDir, sym.name, dt, true, ds.latencyNs);   // additional = true
      }
    }
  }
  for (unsigned i = 0; i < vHandle_.size(); ++i) {
    auto &hd = vHandle_[i];
    PQElem elem;
    elem.id = i;
    // assert column 0 is timestamp
    elem.ts = std::static_pointer_cast<arrow::Int64Array>(hd.batch->column(0))->Value(hd.idx) + hd.latency;
    pq_.push(std::move(elem));
  }
}

// below, arrow related staff

void DataReplayer::initHandle(const std::string& date, const std::string& dir, const std::string& symbol, const std::string& file, bool additional, int64_t latency) {
  fs::path path{dir};
  path.append(symbol);
  path.append("tick");
  path.append(date);
  path.append(file);

  FileHandle hd;
  hd.additional = additional;
  hd.latency = latency;
  auto status = readReturnArrowStatus(path, hd);
  if (!status.ok()) {
    throw std::runtime_error("read file failed: " + status.ToString());
  }

  hd.instrId = instrUniv_.v2k(symbol);
  if (file == "depth.parquet")
    hd.type = engine::DataType::BookDepth;
  else if (file == "quote.parquet" || file == "book_ticker.parquet")
    hd.type = engine::DataType::ToB;
  else if (file == "transaction.parquet")
    hd.type = engine::DataType::Print;
  else
    throw std::runtime_error("initHandle: unexpected parquet file name.");

  vHandle_.push_back(std::move(hd));
}

arrow::Status DataReplayer::readReturnArrowStatus(
    const fs::path &path,
    // out param, as arrow convention requires returning Status
    FileHandle &hd) {
  std::shared_ptr<arrow::io::ReadableFile> infile;
  PARQUET_ASSIGN_OR_THROW(infile, arrow::io::ReadableFile::Open(path));
  // Initialize Arrow's memory pool
  arrow::MemoryPool *pool = arrow::default_memory_pool();
  auto reader_properties = parquet::ReaderProperties(pool);
  reader_properties.disable_buffered_stream();

  // Configure Arrow-specific Parquet reader settings
  auto arrow_reader_props = parquet::ArrowReaderProperties();

  parquet::arrow::FileReaderBuilder reader_builder;
  ARROW_RETURN_NOT_OK(reader_builder.OpenFile(path, /*memory_map=*/false, reader_properties));
  reader_builder.memory_pool(pool);
  reader_builder.properties(arrow_reader_props);

  // Create a Parquet file reader
  ARROW_ASSIGN_OR_RAISE(hd.fileReader, reader_builder.Build());

  ARROW_RETURN_NOT_OK(hd.fileReader->GetRecordBatchReader(&hd.rbReader));
  // update batch and currIdx
  ARROW_RETURN_NOT_OK(hd.rbReader->ReadNext(&hd.batch));

  return arrow::Status::OK();
}

std::optional<PQElem> DataReplayer::updateHandle(FileHandle &hd, int id) {
  ++hd.idx;
  if (hd.idx == hd.batch->num_rows()) {
    // try next batch
    std::shared_ptr<arrow::RecordBatch> nextBatch;
    auto status = hd.rbReader->ReadNext(&nextBatch);
    if (!status.ok()) {
      throw std::runtime_error("Failed to read batch: " + status.ToString());
    }
    if (nextBatch) {
      hd.batch = nextBatch;
      hd.idx = 0;
    } else {  // eof
      return {};
    }
  }
  PQElem elem;
  elem.id = id;
  // assert column 0 is timestamp
  elem.ts = std::static_pointer_cast<arrow::Int64Array>(hd.batch->column(0))->Value(hd.idx) + hd.latency;
  return elem;
}

void DataReplayer::getDepth(const FileHandle &hd) {
  TimeStamp ts = std::static_pointer_cast<arrow::TimestampArray>(hd.batch->column(static_cast<int>(D_COL::TS)))->Value(hd.idx) + hd.latency;
  bool isSnapShot = std::static_pointer_cast<arrow::BooleanArray>(hd.batch->column(static_cast<int>(D_COL::SNAPSHOT)))->Value(hd.idx);
  int sideValue = std::static_pointer_cast<arrow::Int8Array>(hd.batch->column(static_cast<int>(D_COL::SIDE)))->Value(hd.idx);
  SideSgn sideSgn = sideValue == 1 ? SideSgn::BUY : SideSgn::SELL;
  double px = std::static_pointer_cast<arrow::DoubleArray>(hd.batch->column(static_cast<int>(D_COL::PX)))->Value(hd.idx);
  double qty = std::static_pointer_cast<arrow::DoubleArray>(hd.batch->column(static_cast<int>(D_COL::QTY)))->Value(hd.idx);
  InstrId id = hd.instrId;

  msg_.isAdditional = hd.additional;
  msg_.data.type = engine::DataType::BookDepth;
  msg_.data.bookDepth = { ts, px, qty, id, sideSgn, isSnapShot };
}

void DataReplayer::getTranx(const FileHandle &hd) {
  TimeStamp ts = std::static_pointer_cast<arrow::TimestampArray>(hd.batch->column(static_cast<int>(T_COL::TS)))->Value(hd.idx) + hd.latency;
  int8_t sideValue = std::static_pointer_cast<arrow::Int8Array>(hd.batch->column(static_cast<int>(T_COL::SIDE)))->Value(hd.idx);
  SideSgn sideSgn = sideValue == 1 ? SideSgn::BUY : SideSgn::SELL;
  double px = std::static_pointer_cast<arrow::DoubleArray>(hd.batch->column(static_cast<int>(T_COL::PX)))->Value(hd.idx);
  double qty = std::static_pointer_cast<arrow::DoubleArray>(hd.batch->column(static_cast<int>(T_COL::QTY)))->Value(hd.idx);
  InstrId id = hd.instrId;

  msg_.isAdditional = hd.additional;
  msg_.data.type = engine::DataType::Print;
  msg_.data.print = { ts, px, qty, id, sideSgn };
}

void DataReplayer::getQuote(const FileHandle &hd) {
  TimeStamp ts = std::static_pointer_cast<arrow::TimestampArray>(hd.batch->column(static_cast<int>(Q_COL::TS)))->Value(hd.idx) + hd.latency;
  double aq = std::static_pointer_cast<arrow::DoubleArray>(hd.batch->column(static_cast<int>(Q_COL::AQ)))->Value(hd.idx);
  double apx = std::static_pointer_cast<arrow::DoubleArray>(hd.batch->column(static_cast<int>(Q_COL::APX)))->Value(hd.idx);
  double bpx = std::static_pointer_cast<arrow::DoubleArray>(hd.batch->column(static_cast<int>(Q_COL::BPX)))->Value(hd.idx);
  double bq = std::static_pointer_cast<arrow::DoubleArray>(hd.batch->column(static_cast<int>(Q_COL::BQ)))->Value(hd.idx);
  InstrId id = hd.instrId;
  static size_t tobCount = 0;

  msg_.isAdditional = hd.additional;
  msg_.data.type = engine::DataType::ToB;
  msg_.data.toB = { ts, bpx, apx, bq, aq, id, tobCount++ };
}

} // end namespace sim

} // end namespace nblg
