#pragma once

#include "LogMgr.h"
#include "Utilities.h"

#include <set>

namespace nblg {

class EventMgr {
public:
  using EventParamSet = std::multiset<EventParam>;
  using EventParamIterator = EventParamSet::const_iterator;
  using EventParamRange = std::pair<EventParamIterator, EventParamIterator>;

  explicit EventMgr()
      : logger_(logging::getLogger()) {
  }

  void loadFromCSV(const std::string& path, int64_t nowNanoseconds=0) {
    if (nowNanoseconds <= 0) {
      auto tp = std::chrono::system_clock::now();
      nowNanoseconds = std::chrono::duration_cast<std::chrono::nanoseconds>(tp.time_since_epoch()).count();
    }
    LOG_INFO("EventMgr::loadFromCSV path={} now={}", std::string(path), nowNanoseconds);

    std::vector<std::vector<std::string>> tokensVec = readCSV(path, {"time_stamp_ns", "param", "value"});

    for (const auto& tokens : tokensVec) {
      auto ts = TimeStamp(std::stoll(tokens[0]));
      const auto& key = tokens[1];
      const auto& value = tokens[2];
      if (ts > (nowNanoseconds - ONE_SEC_IN_NANO * 86400 * 3)) {
        auto it = emplace(ts, key, value);
        LOG_INFO("EventMgr::loadFromCSV add {}", it->toString());
      } else {
        LOG_WARN("EventMgr::loadFromCSV exclude ts={} key={}", ts, key);
      }
    }
  }

  bool hasAvailEvent(TimeStamp ts) const {
    return !events_.empty() && events_.begin()->ts <= ts;
  }

  EventParamRange getAvailEvents(TimeStamp ts) const {
    if (hasAvailEvent(ts)) [[likely]] {
      EventParam tmp;
      tmp.ts = ts;
      auto last = events_.upper_bound(tmp);
      return {events_.begin(), last};
    }
    throw std::runtime_error("EventMgr::getAvailEvents no avail event!");
  };

  EventParamIterator emplace(TimeStamp ts, const std::string& key, const std::string& value) {
    return events_.insert({ts, key, toParamValue(value)});
  }

  void erase(EventParamIterator first, EventParamIterator last) {
    events_.erase(first, last);
  }

  static ParamValue toParamValue(const std::string& str) {
    try {
      size_t pos;
      int intVal = std::stoi(str, &pos);
      if (pos == str.length()) {
        return ParamValue(intVal);
      }

      double doubleVal = std::stod(str, &pos);
      if (pos == str.length()) {
        return ParamValue(doubleVal);
      }

      return ParamValue(str);
    } catch (const std::exception& e) {
      return ParamValue(str);
    }
  }

private:
  logging::Logger* logger_;
  EventParamSet events_;
};

} // namespace nblg

