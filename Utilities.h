#pragma once

#include "Macros.h"
#include "SpinLock.h"
#include "nlohmann/json.hpp"
#include "quill/bundled/fmt/format.h"

#include "boost/date_time/posix_time/posix_time.hpp"

#include <array>
#include <atomic>
#include <cmath>
#include <chrono>
#include <fstream>
#include <iostream>
#include <memory>
#include <mutex>
#include <set>
#include <variant>
#include <pthread.h>
#include <unistd.h>

namespace fmt = fmtquill;
namespace nblg {

#define likely(x)   __builtin_expect((x), 1)
#define unlikely(x) __builtin_expect((x), 0)
#define if_likely(x) if (likely((x)))
#define if_unlikely(x) if (unlikely((x)))

template<typename E>
constexpr E operator|(E lhs,E rhs){
  typedef typename
  std::underlying_type<E>::type underlying;
  return static_cast<E>(
          static_cast<underlying>(lhs)
          | static_cast<underlying>(rhs));
}

template<typename E>
constexpr E operator&(E lhs,E rhs){
  typedef typename
  std::underlying_type<E>::type underlying;
  return static_cast<E>(
          static_cast<underlying>(lhs)
          & static_cast<underlying>(rhs));
}

template<typename E>
constexpr E& operator|=(E& lhs,E rhs){
  typedef typename
  std::underlying_type<E>::type underlying;
  lhs = static_cast<E>(
          static_cast<underlying>(lhs)
          | static_cast<underlying>(rhs));
  return lhs;
}

template<typename E>
constexpr E& operator&=(E& lhs,E rhs){
  typedef typename
  std::underlying_type<E>::type underlying;
  lhs = static_cast<E>(
          static_cast<underlying>(lhs)
          & static_cast<underlying>(rhs));
  return lhs;
}


template<typename E>
constexpr E operator ~ (const E& rhs){ //bitwise not
  typedef typename
  std::underlying_type<E>::type underlying;
  return static_cast<E>(
          ~static_cast<underlying>(rhs));
}

//template<typename E>
//constexpr bool operator ! (const E& rhs){ //bitwise not
//  typedef typename
//  std::underlying_type<E>::type underlying;
//  return !static_cast<underlying>(rhs);
//}

//template<typename E>
//constexpr bool operator && (E lhs,E rhs){
//  typedef typename
//  std::underlying_type<E>::type underlying;
//  return static_cast<underlying>(lhs) && static_cast<underlying>(rhs);
//}
//
//template<typename E>
//constexpr bool operator || (E lhs,E rhs){
//  typedef typename
//  std::underlying_type<E>::type underlying;
//  return static_cast<underlying>(lhs) || static_cast<underlying>(rhs);
//}

template<typename T>
std::vector<T>& operator+=(std::vector<T>& vec1, const std::vector<T>& vec2) {
  //vec1.insert(vec1.end(), vec2.begin(), vec2.end()); //RH: why this does not work? and we have to use the below loop?
  for(const auto& e : vec2) {
    vec1.push_back(e);
  }
  return vec1;
}

inline
std::string nano2str(int64_t nanoTimestamp) {
  using namespace boost::posix_time;
  microseconds ts(size_t(nanoTimestamp / 1000)); // 1e3 double leads to precision problem
  ptime timePoint = from_time_t(0) + ts;
  return to_iso_extended_string(timePoint);
}

using TimeStamp = std::int64_t;
static constexpr TimeStamp END_OF_TIME = std::numeric_limits<TimeStamp>::max();
static constexpr TimeStamp START_OF_TIME = std::numeric_limits<TimeStamp>::min();

using TD = boost::posix_time::time_duration;
using SECOND = boost::posix_time::seconds;


enum class TradingStatus {
  INVALID = 0,
  MARKET_OPEN = 1 << 0, //market is open or NOT
  ALLOW_TRADING = 1 << 1, //engine can send orders or NOT
  ALLOW_OPEN_POSITION = 1 << 2, //if 0, engine can ONLY send orders that close positions
  ALLOW_EVENT = 1 << 3,         //if 1, engine can handle events REGARDLESS of OPEN_POSITION bit above
};

class TradingStatusMgr {
public:
  bool isMarketOpen() const {
    return static_cast<int>(status_ & TradingStatus::MARKET_OPEN);
  }

  bool allowTrading() const {
    return static_cast<int>(status_ & TradingStatus::ALLOW_TRADING);
  }

  bool allowOpenPos() const {
    return static_cast<int>(status_ & TradingStatus::ALLOW_OPEN_POSITION);
  }

  TradingStatus getStatus() const {
    return status_;
  }

  void setStatus(TradingStatus status) {
    // if (status == TradingStatus::INVALID)  // we don't allow manually reset into INVALID
    //   return;
    std::scoped_lock lock(spinlock_);
    if (stashedStatus_ == TradingStatus::INVALID) // normal situation
      status_ = status;
    else  // during disconnection->restart stage, outside scheduler may want to set status (although rare)
      stashedStatus_ = status;
  }

  void stashStatus() {
    std::scoped_lock lock(spinlock_);
    stashedStatus_ = status_;
    status_ = TradingStatus::INVALID; // intermediate stage in restarting
  }

  // would be called at the end of Gateway::reqApiConnect()
  void stashPopStatus() {
    std::scoped_lock lock(spinlock_);

    // this check is for the initial start
    if (stashedStatus_ == TradingStatus::INVALID)
      return;

    status_ = stashedStatus_;
    stashedStatus_ = TradingStatus::INVALID;
  }

  void onEventUpdate(const std::string& val) {
    // TODO: use starts_with and lower in c++20
    TradingStatus status = TradingStatus::INVALID;
    if (val == "dataOnly") {
      status |= TradingStatus::MARKET_OPEN;
    } else if (val == "trading") {
      status |= TradingStatus::MARKET_OPEN | TradingStatus::ALLOW_TRADING | TradingStatus::ALLOW_OPEN_POSITION;
    } else if (val == "closePos") {
      status |= TradingStatus::MARKET_OPEN | TradingStatus::ALLOW_TRADING;
    } else if (val == "shutdown") {
      ;
    } else {
      //fmtquill::print("Error Unknown tradingStatus {}. ignored.\n", val);
      fmt::print("Error Unknown tradingStatus {}. ignored.\n", val);
      return;
    }
    setStatus(status);
  }

  TradingStatus closeTrading() {
    auto old = getStatus();
    TradingStatus status = old & ~(TradingStatus::ALLOW_TRADING | TradingStatus::ALLOW_OPEN_POSITION);
    setStatus(status);
    return old;
  }

  TradingStatusMgr() : status_(TradingStatus::INVALID) {}

private:
  SpinLock spinlock_;
  TradingStatus status_;
  TradingStatus stashedStatus_ = TradingStatus::INVALID; // disconnection->restart, this != INVALID

  static constexpr TradingStatus ORDER_ALLOWED
          = (TradingStatus::MARKET_OPEN | TradingStatus::ALLOW_TRADING);

};

using OrderHandle = std::int64_t;
static constexpr OrderHandle NO_ORDER = -1;

enum class SideSgn {
  SELL = -1,
  INVALID = 0,
  BUY = 1
};

//this way, different KEY types are NOT interchangeable.
//but run time cost is the same as a native int.
template<size_t TAG>
struct GenericID {
  constexpr static int INVALID_ID = -1;

  bool isValid() const {
    return id != INVALID_ID;
  }

  int id = INVALID_ID;

  explicit GenericID(int i) : id(i) {
    if(i < -1) {
      throw std::runtime_error("KEY must be -1 or greater");
    }
  }

  std::string toStr() const {
    return std::to_string(id);
  }

  explicit operator std::string() const {
    return std::to_string(id);
  }

  GenericID() : id(INVALID_ID) {}
//  GenericID(const GenericID& rhs) {
////    if (rhs.id < 0) {
////      throw std::runtime_error("when copying KEY must be 0 or greater");
////    }
//    *this = rhs;
//  }
//
//  GenericID& operator = (const GenericID& rhs) {
////    if (rhs.id < 0) {
////      throw std::runtime_error("when copying KEY must be 0 or greater");
////    }
//    return *this = rhs;
//  };

  bool operator == (const GenericID& other) const {
    return id == other.id;
  }

  bool operator != (const GenericID& other) const {
    return !(*this == other);
  }

  int toInt() const {
    return id;
  }
};

using InstrId = GenericID<0>;
using EngineId = GenericID<1>;

struct Order {
  enum class TimeInForce {
    INVALID = 0,
    IOC = 1,
    GTX = 2
  };

  enum class Type {
    INVALID = 0,
    LIMIT = 1,
    LIMIT_MAKER = 2
  };

  enum class Kind {
    INVALID = 0,
    NEW_ORDER = 1,
    CANCEL_ORDER = 2,
    UPDATE_QTY = 3
  };

  static Order createOrder(EngineId id, TimeInForce tif, SideSgn sgn, std::int64_t handle, double px, double qty)
  {
    return Order(id, tif, sgn, handle, px, qty);
  }

  EngineId engineId;
  InstrId instrId;
  TimeInForce tif = TimeInForce::INVALID;
  Kind kind = Kind::INVALID;
  Type type = Type::INVALID;
  SideSgn side;
  OrderHandle handle = NO_ORDER;
  double px = NAN;
  double qty = NAN;

#ifdef BENCHMARK_LATENCY_ENABLED
  TimeStamp recvTime;
  TimeStamp bufferTime;
#endif

  Order(EngineId id, TimeInForce t, SideSgn s, std::int64_t h, double p, double q) :
          engineId(id), tif(t), side(s), handle(h), px(p), qty(q) {}
  Order() = default;

  std::string toStr() const {
    return fmt::format("Order engineId:{} tif:{} side:{} handle:{} px:{} qty:{}",
        engineId.toStr(), static_cast<int>(tif), static_cast<int>(side), handle, px, qty);
  }

  bool isValid() const {
    return handle != NO_ORDER;
  }

};


struct ToB {
  TimeStamp ts;
  double bpx;
  double apx;
  double bq;
  double aq;
  InstrId id;
  size_t counter = 0;

  static ToB makeFromFv(InstrId id, TimeStamp t0, double fv, double sprd, double bq = 1.0, double aq = 1.0) {
    return ToB{ t0, fv - sprd, fv + sprd, bq, aq, id};
  }

  std::string toStr() const {
    return fmt::format("ToB ts:{} bpx:{} bq:{} apx:{} aq:{} id:{} cnt:{}",
        nano2str(ts), bpx, bq, apx, aq, id.toStr(), counter);
  }
};

struct Print {
  TimeStamp ts;
  double px;
  double qty;
  InstrId id;
  SideSgn sideSgn;

  std::string toStr() const {
    return fmt::format("Print ts:{} px:{} qty:{} id:{} side:{}",
        nano2str(ts), px, qty, id.toStr(), static_cast<int>(sideSgn));
  }
};

struct BookDepth {
  TimeStamp ts;
  double px;
  double qty;
  InstrId id;
  SideSgn sideSgn;
  bool isSnapShot;

  std::string toStr() const {
    return fmt::format("BookDepth ts:{} px:{} qty:{} id:{} side:{} ss:{}",
        nano2str(ts), px, qty, id.toStr(), static_cast<int>(sideSgn), int(isSnapShot));
  }
};

struct Pos {
  enum class Source {
    Order,
    Query,
  };

  //we shall remove this later. here just for compatibility
  static Pos make(InstrId id_in, double pos, Source source) {
    Pos u;
    u.id = id_in;
    u.position = pos;
    u.source = source;
    return u;
  }


  static Pos make(InstrId id_in, double pos, Source source, TimeStamp t) {
    Pos u;
    u.id = id_in;
    u.position = pos;
    u.source = source;
    u.ts = t;
    return u;
  }

  double position;
  InstrId id;
  Source source;
  TimeStamp ts = START_OF_TIME;

  std::string toStr() const {
    return fmt::format("Pos id:{} position:{}", id.toStr(), position);
  }
};

struct OrderUpdate {
  enum class Status {
    INVALID, //0
    PendingNew,//1
    New,//2
    PartiallyFilled,//3
    Filled,//4
    Cancelled,//5
    Rejected, //6
  };

  EngineId engineId;
  InstrId id;
  OrderHandle handle;
  Status status = Status::PendingNew;
  double lastFilledQty = NAN;
  double lastFilledPx = NAN;
  TimeStamp ts = START_OF_TIME;
  SideSgn side = SideSgn::INVALID;

  OrderUpdate() : handle(NO_ORDER), status(Status::INVALID) {} //, filledQty(0), filledAP(0) {}
  OrderUpdate(Status st, OrderHandle h, double fill = 0.0) : handle(h), status(st) {}

  OrderUpdate(const Order& order, Status s, double p, double q, TimeStamp t) : engineId(order.engineId),
                                    id(order.instrId),
                                    handle(order.handle),
                                    status(s), lastFilledQty(q), lastFilledPx(p), ts(t), side(order.side)
  {
  }

  //, filledQty(fill) {}

  std::string toStr() const {
    std::string statusStr;
    switch (status) {
      case Status::INVALID:
        statusStr = "Invalid";
        break;
      case Status::PendingNew:
        statusStr = "PendingNew";
        break;
      case Status::New:
        statusStr = "New";
        break;
      case Status::PartiallyFilled:
        statusStr = "PartiallyFilled";
        break;
      case Status::Filled:
        statusStr = "Filled";
        break;
      case Status::Cancelled:
        statusStr = "Cancelled";
        break;
      case Status::Rejected:
        statusStr = "Rejected";
        break;
    }
    return fmt::format("OrderUpdate id:{} handle:{} status:{} lastFilledPx:{} lastFilledPx:{}",
        engineId.toStr(),
        id.toStr(), handle, statusStr, lastFilledQty, lastFilledPx);
  }
};

class GlobalCounter {
private:
  std::atomic<std::uint64_t> counter = 0;

public:
  std::uint64_t getCounter() {
    return counter.fetch_add(1);
  }
};


class CustomLock { //RH : this can be improved using two buffers. one for read and one for write
  std::atomic<int> lockVar{0};
  static constexpr int WRITE_LOCKED = -1;

public:
  void lock_shared() { //for reader
    int expected;
    do {
      expected = lockVar.load();
      while (expected == WRITE_LOCKED) {
        expected = lockVar.load();
      }
    } while (!lockVar.compare_exchange_weak(expected, expected + 1));
  }

  void unlock_shared() { //for reader
    lockVar.fetch_sub(1);
  }

  void lock() { //for writer
    int expected = 0;
    while (!lockVar.compare_exchange_weak(expected, WRITE_LOCKED)) {
      expected = 0;
    }
  }

  void unlock() { //for writer
    lockVar.store(0);
  }
};


class FlagLock {
  std::atomic<int> lockVar{0};

public:
  void readDone(int flag) {
    //RH : this can be replaced with counter? as read checks if its index is less than write index
    lockVar.fetch_and(~flag);
  }

  bool isWritable() const {
    return lockVar.load() == 0;
  }

  void store(int flag) {
    lockVar.store(flag);
  }
};

//RH : TODO shall be align to cache line or make it PACKED?
template<typename T>
class SIMRBuffer final {
private:
  size_t capacity_;
  std::vector<T> buffer_; //for better cache alignment, we separate buffer and flags
  std::vector<FlagLock> flags_;
  std::atomic<size_t> writerIdx_ = 0;
  std::atomic<size_t> allFlags_ = 0;
  std::mutex initReaderMutex_;
  char currentReaderCounter_ = 0;
  std::vector<size_t> vReaderIdx_;
  bool hasWriter_ = false;

public:
  DELETE_COPY_AND_ASSIGN(SIMRBuffer);

  SIMRBuffer(int capacity, T initValue) {
    if (capacity < 0) {
      throw std::runtime_error("SIMRBuffer size must be greater than 0");
    }
    capacity_ = capacity;
    buffer_ = std::vector<T>(capacity_, initValue);
    flags_ = std::vector<FlagLock>(capacity_);
  }

  SIMRBuffer() : capacity_(0) { //RH: do we need this ?
  }

  void setSize(size_t capacity, T initValue) {
    capacity_ = capacity;
    buffer_ = std::vector<T>(capacity_, initValue);
    flags_ = std::vector<FlagLock>(capacity_);
  }

  class Reader {
  public:
    // user should take care of thread-safety
    Reader(SIMRBuffer& holder) :
    holder_(holder),
    myFlag_(1 << holder.currentReaderCounter_),
    myIndex_(holder.currentReaderCounter_) {
      if (holder.currentReaderCounter_ >= 64 ) {
        throw std::runtime_error("Do not support more than 32 readers");
      }
      ++holder.currentReaderCounter_;
      holder_.vReaderIdx_.push_back(0);
      holder_.allFlags_ |= myFlag_;
    }

    bool canRead() const {
      auto& indexRaw = holder_.vReaderIdx_[myIndex_];
      return indexRaw < holder_.writerIdx_.load();
    }

    bool read(T &result) const {
      auto& indexRaw = holder_.vReaderIdx_[myIndex_];
      if (indexRaw >= holder_.writerIdx_.load()) {
        //        static size_t readWaitCounter = 0;
        //        if(readWaitCounter % 100 == 1) {
        //          std::cout << "read wait counter = " << readWaitCounter << std::endl;
        //        }
        //        ++readWaitCounter;
        return false;
      }
      auto index = indexRaw % holder_.capacity_; //RH: this can be optimized by saving index ?
      result = holder_.buffer_[index]; //RH: we can save this copy by adding another handle function
      holder_.flags_[index].readDone(myFlag_);
      //      std::cout << "Reader : myIndex " <<  indexRaw << " index " << index
      //                << " flag " << myFlag_ << std::endl;
      ++indexRaw;
      return true;
    }

  private:
    SIMRBuffer& holder_;
    const int myFlag_;
    const int myIndex_;
  };

  std::unique_ptr<Reader> getReader() {
    return std::make_unique<Reader>(*this);
  }

  class Writer{
  public:
    Writer(SIMRBuffer& holder) : holder_(holder) {
      if (holder.hasWriter_)
        throw std::runtime_error("SIMRBuffer already has a writer");

      holder.hasWriter_ = true;
    }

    void write(const T &result) { //TODO : this can be optimized using placement new

      auto index = holder_.writerIdx_ % holder_.capacity_;

      while(!holder_.flags_[index].isWritable()) { 
        if (!lastWait_) {
          ++writeWaitCounter_;
          std::cout << "write wait counter = " << writeWaitCounter_ << std::endl;
        }
        lastWait_ = true;
      }
      lastWait_ = false;
      holder_.buffer_[index] = result;
      holder_.flags_[index].store(holder_.allFlags_);
      //can use std::memory_order_release ?
      holder_.writerIdx_.fetch_add(1);
    }

    bool tryWrite(const T &result) { //TODO : this can be optimized using placement new

      auto index = holder_.writerIdx_ % holder_.capacity_;

      if(!holder_.flags_[index].isWritable())
        return false;

      holder_.buffer_[index] = result;
      holder_.flags_[index].store(holder_.allFlags_);
      holder_.writerIdx_.fetch_add(1);
      return true;
    }

    size_t getLagStatus() const {
      size_t lag = 0;
      // index may change concurrently, but a roughly guess is OK
      for (auto readerIdx : holder_.vReaderIdx_)
        lag = std::max(lag, holder_.writerIdx_ - readerIdx);
      return lag;
    }

  private:
    SIMRBuffer& holder_;
    size_t writeWaitCounter_ = 0;
    bool lastWait_ = false;
  };

  std::unique_ptr<Writer> getWriter() {
    return std::make_unique<Writer>(*this);
  }
};

template <typename T, size_t Capacity>
class RingBuffer {
  static_assert(Capacity > 0, "Capacity must be greater than 0");

public:
  RingBuffer(T initValue) : head_(0), tail_(0), size_(0), buffer_(Capacity, initValue) {}

  void push(const T& value) {
    if (size_ == Capacity) {
      throw std::overflow_error("Ring buffer is full");
    }
    buffer_[tail_] = value;
    tail_ = (tail_ + 1) % Capacity; // Let compiler optimize if possible
    ++size_;
  }

  void pop() {
    if (empty()) {
      throw std::underflow_error("Ring buffer is empty");
    }
    head_ = (head_ + 1) % Capacity; // Let compiler optimize if possible
    --size_;
  }

  T& front() {
    if (empty()) {
      throw std::underflow_error("Ring buffer is empty");
    }
    return buffer_[head_];
  }

  const T& front() const {
    if (empty()) {
      throw std::underflow_error("Ring buffer is empty");
    }
    return buffer_[head_];
  }

  bool empty() const {
    return size_ == 0;
  }

  size_t size() const {
    return size_;
  }

  size_t capacity() const {
    return Capacity;
  }

private:
  std::vector<T> buffer_;
  size_t head_;
  size_t tail_;
  size_t size_;
};

inline
double customMin(double a, double b) {
  if (std::isnan(a)) {
    return b;
  } else if (std::isnan(b)) {
    return a;
  }
  return std::min(a, b);
}

inline
double customMax(double a, double b) {
  if (std::isnan(a)) {
    return b;
  } else if (std::isnan(b)) {
    return a;
  }
  return std::max(a, b);
}

//inline std::string epochToReadable(std::chrono::nanoseconds epoch) {
//  // Convert nanoseconds to seconds
//  std::chrono::seconds sec = std::chrono::duration_cast<std::chrono::seconds>(epoch);
//
//  // Convert seconds to time_t
//  std::time_t time = sec.count();
//
//  // Convert time_t to struct tm (local time)
//  std::tm* tm = std::localtime(&time);
//
//  // Format the time as a string
//  std::stringstream ss;
//  ss << std::put_time(tm, "%Y-%m-%d:%H:%M:%S");
//  return ss.str();
//}
//
//inline std::string epochToReadable(size_t epoch) {
//  return epochToReadable(std::chrono::nanoseconds(epoch));
//}

inline
std::string durationToString(std::chrono::nanoseconds duration) {
  using namespace std::chrono;

  auto hours = duration_cast<std::chrono::hours>(duration);
  duration -= hours;

  auto minutes = duration_cast<std::chrono::minutes>(duration);
  duration -= minutes;

  auto seconds = duration_cast<std::chrono::seconds>(duration);
  duration -= seconds;

  auto milliseconds = duration_cast<std::chrono::milliseconds>(duration);

  return std::to_string(hours.count()) + "h " +
         std::to_string(minutes.count()) + "m " +
         std::to_string(seconds.count()) + "s " +
         std::to_string(milliseconds.count()) + "ms";
}

template <typename T>
std::string toString(const T& value) {
  std::ostringstream oss;
  oss << value;
  return oss.str();
}



//time: 2022-07-17 19:44:00.000
inline void GetDateTime(char const* time, long long& yyyymmdd, long long& hhmmss) {
  int yyyy, mm, dd, hr, mn, sc, ms;
  if (std::sscanf(time, "%d-%d-%d %d:%d:%d.%d", &yyyy, &mm, &dd, &hr, &mn, &sc, &ms) != 7) // NOLINT
  {
    //throw TradingException(std::string("Failed to parse timestamp ") + timestamp);
    return ;
  }
  yyyymmdd = yyyy * 10000 + mm * 100 + dd;
  hhmmss = sc + 100 * (mn + 100 * hr);
  return ;
}

// TODO
// tm_sec + tm_min*60 + tm_hour*3600 + tm_yday*86400 +
//     (tm_year-70)*31536000 + ((tm_year-69)/4)*86400 -
//     ((tm_year-1)/100)*86400 + ((tm_year+299)/400)*86400
//zoneHour:转换成指定的时区的小时数（可正可负），默认是0
//return:(from 1970.01.01:00:00:00 s)
inline long long toTimestamp(long long yyyymmdd, long long hhmmss, long long zoneHour=0) {
  struct tm stm;
  stm.tm_year = (int)(yyyymmdd / 10000 - 1900);
  stm.tm_mon = (int)(yyyymmdd % 10000 / 100 - 1);
  stm.tm_mday = (int)(yyyymmdd % 100);
  stm.tm_hour = (int)(hhmmss / 10000);
  stm.tm_min = (int)(hhmmss % 10000 / 100);
  stm.tm_sec = (int)(hhmmss % 100);
  stm.tm_isdst = -1;

  long long clock = mktime(&stm);
  clock += zoneHour * 60 * 60;  //转换成指定时区的秒数
  return clock;
}

inline int64_t toEpochNanoseconds(int yyyymmdd, int hhmmssSSS) {
  static const int cumdays[12] = {0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334};

  auto [year, mmdd] = std::div(yyyymmdd, 10000);
  auto [tm_mon, tm_mday] = std::div(mmdd, 100);
  --tm_mon;

  auto [hhmmss, ms] = std::div(hhmmssSSS, 1000);
  auto [tm_hour, mmss] = std::div(hhmmss, 10000);
  auto [tm_min, tm_sec] = std::div(mmss, 100);

  int days = (year - 1970) * 365 + cumdays[tm_mon]
    + (year - 1968) / 4
    - (year - 1900) / 100
    + (year - 1600) / 400;
  if ((year % 4) == 0 && ((year % 100) != 0 || (year % 400) == 0) && tm_mon < 2)
    --days;
  days += tm_mday - 1;
  return days * 86400000000000LL
    + tm_hour * 3600000000000LL
    + tm_min * 60000000000LL
    + tm_sec * 1000000000LL
    + ms * 1000000LL;
}

inline std::vector<std::vector<std::string>> readCSV(const std::string& path, const std::vector<std::string>& columns, const char delim=',') {
  std::ifstream ifs(path);
  if (!ifs.good()) {
    throw std::runtime_error("readCSV failed to open \"" + path + "\"");
  }

  std::vector<std::vector<std::string>> selTokensVec;
  std::vector<int> indexes;
  indexes.reserve(columns.size());
  std::string line;

  while (std::getline(ifs, line)) {
    size_t pos = line.find_first_not_of(" \t");
    if (pos == std::string::npos || line[pos] == '#') {
      continue;
    }
    std::vector<std::string> tokens;
    std::istringstream iss(line);
    std::string token;
    while (std::getline(iss, token, delim)) {
      tokens.push_back(token);
    }

    if (indexes.empty()) {
      // header, specific or all columns
      if (columns.empty()) {
        for (unsigned i = 0; i < tokens.size(); ++i) {
          indexes.push_back(i);
        }
      } else {
        for (const auto& col : columns) {
          auto it = std::find(tokens.begin(), tokens.end(), col);
          if (it != tokens.end()) {
            indexes.push_back(it - tokens.begin());
          } else {
            throw std::runtime_error("readCSV cannot find \"" + col + "\" in header");
          }
        }
      }
    } else {
      std::vector<std::string> selTokens;
      selTokens.reserve(indexes.size());
      for (auto i : indexes) {
        selTokens.push_back(tokens[i]);
      }
      selTokensVec.emplace_back(selTokens);
    }
  }

  return selTokensVec;
}

//RH: TODO, we shall move this inside EventParam as nested!
using ParamValue = std::variant<int, double, std::string>;

struct EventParam {
  TimeStamp ts;
  std::string key;
  ParamValue value;

  bool operator<(const EventParam& ep) const {
    return ts < ep.ts;
  }

  std::string toString() const {
    return std::visit(
      [this](const auto& arg) {
        return fmt::format("event: {{ts: {}, key: {}, val: {}}}", ts, key, arg);
      },
      value);
  }
};

struct EngineParamUpdate {
  static constexpr int N_C = 5;

  double s2 = NAN;
  double actual = NAN;
  double forecast = NAN;
  double previous = NAN;
  std::array<double, N_C> cs;
  int e = 0;
  int t = 0;

  EngineParamUpdate() {
    cs.fill(NAN);
  }

  EngineParamUpdate(const nlohmann::json& node) {
    cs.fill(NAN);

    s2 = node.value("s2", NAN);
    actual = node.value("actual", NAN);
    forecast = node.value("forecast", NAN);
    previous = node.value("previous", NAN);

    char key[64];
    for (int i = 0; i < EngineParamUpdate::N_C; ++i) {
      snprintf(key, sizeof(key), "c%d", i);
      cs[i] = node.value(key, NAN);
    }

    e = node.value("e", 0);
  }

  //to string
  std::string toString() const {
    return fmt::format("s2: {}, actual: {}, forecast: {}, previous: {}, c0: {}, c1: {}, c2: {}, c3: {}, c4: {}, e: {}",
      s2, actual, forecast, previous, cs[0], cs[1], cs[2], cs[3], cs[4], e);
  }
};

struct TradingStatusParam {
  static constexpr std::string_view MarketOpen        = "MARKET_OPEN";
  static constexpr std::string_view AllowTrading      = "ALLOW_TRADING";
  static constexpr std::string_view AllowOpenPosition = "ALLOW_OPEN_POSITION";
  static constexpr std::string_view AllowEvent        = "ALLOW_EVENT";

  bool marketOpen        = false;
  bool allowTrading      = false;
  bool allowOpenPosition = false;
  bool allowEvent        = false;

  TradingStatusParam(const nlohmann::json& node) {
    marketOpen        = node.value(MarketOpen.data(), false);
    allowTrading      = node.value(AllowTrading.data(), false);
    allowOpenPosition = node.value(AllowOpenPosition.data(), false);
    allowEvent        = node.value(AllowEvent.data(), false);
  }
};


inline int round2int(double x) {
  return static_cast<int>(std::round(x));
}


inline void setCPUAffinity(pthread_t thread, int i) {
  cpu_set_t cpuset;
  CPU_ZERO(&cpuset);
  CPU_SET(i, &cpuset);
  int rc = pthread_setaffinity_np(thread, sizeof(cpu_set_t), &cpuset);
  if (rc != 0) {
    throw std::runtime_error("Error calling pthread_setaffinity_np: " + std::to_string(rc));
  }
}


template<typename M, typename K, typename V>
V fromMap(const M& m, const K& key, const V& defaultValue) {
  auto it = m.find(key);
  if (it != m.end()) {
    return it->second;
  }
  return defaultValue;
}

inline std::vector<std::string> splitString(const std::string& str, char delimiter) {
  std::vector<std::string> tokens;
  std::stringstream ss(str);
  std::string token;

  while (std::getline(ss, token, delimiter)) {
    tokens.push_back(token);
  }

  return tokens;
}

constexpr static double KILO  = 1e3;    // Thousand
constexpr static double MEGA  = 1e6;    // Million
constexpr static double GIGA  = 1e9;
constexpr static double MILLI = 1e-3;
constexpr static double MICRO = 1e-6;
constexpr static double NANO = 1e-9;
constexpr static double ONE_BPS = 1e-4;

constexpr static TimeStamp ONE_SEC_IN_NANO = static_cast<int64_t>(1e9);
constexpr static TimeStamp ONE_MS_IN_NANO = static_cast<int64_t>(1e6);
constexpr static TimeStamp ONE_US_IN_NANO = static_cast<int64_t>(1e3);

inline int64_t getEpochSs() {
  return std::chrono::duration_cast<std::chrono::seconds>(
      std::chrono::system_clock::now().time_since_epoch()).count();
}

inline int64_t getEpochMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
      std::chrono::system_clock::now().time_since_epoch()).count();
}

inline int64_t getEpochNs() {
  return std::chrono::duration_cast<std::chrono::nanoseconds>(
      std::chrono::system_clock::now().time_since_epoch()).count();
}

inline std::string expandHomePath(const std::string& path) {
  if (path.empty() || path[0] != '~') {
    return path;
  }

  const char* home = std::getenv("HOME");
  if (!home) {
    throw std::runtime_error("Unable to read HOME environment var");
  }
  return std::string(home) + path.substr(1);
}

inline std::string getStrFromFile(const std::string& path) {
  auto path2 = expandHomePath(path);
  std::ifstream ifs(path2);
  if (!ifs.is_open()) {
    throw std::runtime_error("Failed to open file: " + path2);
  }
  return std::string((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
}

inline nlohmann::json getJsonFromFile(const std::string& path) {
  auto path2 = expandHomePath(path);
  std::ifstream ifs(path2);
  if (!ifs.is_open()) {
    throw std::runtime_error("Failed to open json file: " + path2);
  }

  nlohmann::json node;
  ifs >> node;
  return node;
}

template <typename Container>
inline std::string join(const Container& tokens,
                        const std::string& prefix,
                        const std::string& suffix,
                        const std::string& delimiter) {
  std::string str;
  bool first = true;

  for (const auto& token : tokens) {
    if (!first) {
      str += delimiter;
    }
    first = false;
    str += prefix + token + suffix;
  }

  return str;
}

inline double roundToMultiple(double x, double y) {
  return std::round(x / y) * y;
}

inline std::string expandLogPath(const std::string& filepath) {
  // Get the current timestamp in the format YYYYMMDDhhmmss
  std::time_t now = std::time(nullptr);
  char timestamp[16];
  std::strftime(timestamp, sizeof(timestamp), "%Y%m%d%H%M%S", std::localtime(&now));

  // Find the last '/' to separate the directory and filename
  size_t lastSlashPos = filepath.find_last_of("/\\");
  std::string directory = (lastSlashPos == std::string::npos) ? "" : filepath.substr(0, lastSlashPos + 1);

  // Find the last '.' to separate the filename and extension
  size_t lastDotPos = filepath.find_last_of('.');
  std::string filename = (lastDotPos == std::string::npos) 
    ? filepath.substr(lastSlashPos + 1) 
    : filepath.substr(lastSlashPos + 1, lastDotPos - lastSlashPos - 1);
  std::string extension = (lastDotPos == std::string::npos) ? "" : filepath.substr(lastDotPos);

  // Construct the new filepath with the timestamp
  std::string expanded = directory + filename + "_" + timestamp + extension;
  std::string symlinkPath = directory + filename + "_latest" + extension;
  std::string relativeTarget = expanded.substr(directory.length());
  std::remove(symlinkPath.c_str());

  // Create a new symlink
  if (symlink(relativeTarget.c_str(), symlinkPath.c_str()) != 0) {
    perror("symlink");
    throw std::runtime_error("Failed to create symlink: " + symlinkPath);
  }

  return expanded;
}

} //end namespace nblg


namespace std {

template<size_t T>
std::string to_string(const nblg::GenericID<T>& id) {
  return std::to_string(id.id);
}


inline std::string to_string(nblg::OrderUpdate::Status status) {
  using Status = nblg::OrderUpdate::Status;
  static std::map<Status, std::string> status_strings = {
          {Status::PendingNew, "PendingNew"},
          {Status::New, "New"},
          {Status::PartiallyFilled, "PartiallyFilled"},
          {Status::Filled, "Filled"},
          {Status::Cancelled, "Cancelled"},
          {Status::Rejected, "Rejected"}
  };

  auto it = status_strings.find(status);
  if (it != status_strings.end()) {
    return it->second;
  }
  throw std::runtime_error("Unknown OrderUpdate::Status " + std::to_string(static_cast<int>(status)));
}

template<size_t TAG>
struct hash<nblg::GenericID<TAG> > {
std::size_t operator()(const nblg::GenericID<TAG> &id) const {
  //TODO: why this is not working?
//    if(unlikely(id.id < 0)) { //so we can not has -1
//      throw std::runtime_error("hashing negative id");
//    }
  return std::hash<std::size_t>()(id.id);
}
};

} //end namespace std
