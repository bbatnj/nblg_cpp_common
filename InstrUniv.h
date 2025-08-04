#pragma once
#include <unordered_map>
#include <unordered_set>
#include <string>
#include <stdexcept>

#include "Utilities.h"
#include "Macros.h"



namespace nblg {


template<typename KEY, typename VALUE>
class K2V11 {
public:
  K2V11() = default;
  DELETE_COPY_AND_ASSIGN(K2V11);
  DELETE_MOVE_AND_ASSIGN(K2V11);

  const VALUE& k2v(const KEY& i) const {
    return by_key_.at(i);
  };

  const KEY& v2k(const VALUE& value) const {
    return by_value_.at(value);
  };

  void add(const KEY& i, const VALUE& name) {
    if (by_value_.count(name) > 0) {
      throw std::runtime_error("name already exist");
    }
    by_value_.emplace(name, KEY(i));
    by_key_.emplace(i, name);
  }

  bool existK(const KEY& i) const {
    return by_key_.count(i) > 0;
  }

  bool existV(const VALUE& i) const {
    return by_value_.count(i) > 0;
  }

  size_t size() const {
    return by_key_.size();
  }

  void remove(const KEY& i) {
    if (by_key_.count(i) == 0) {
      throw std::runtime_error("id does not exist" + std::string(i));
    }
    by_value_.erase(by_key_[i]);
    by_key_.erase(i);
  }

  void removeByName(const VALUE& name) {
    if (by_value_.count(name) == 0) {
      throw std::runtime_error("name does not exist for " + std::to_string(name));
    }
    by_key_.erase(by_value_[name]);
    by_value_.erase(name);
  }

  const std::unordered_map<VALUE, KEY>& getAllByName() const {
    return by_value_;
  }

  const std::unordered_map<KEY, VALUE>& getAllByKey() const {
    return by_key_;
  }

  const std::vector<KEY> getAllKeys() const {
    std::vector<KEY> keys;
    for (const auto& e : by_key_) {
      keys.push_back(e.first);
    }
    return keys;
  }

  const std::vector<VALUE> getAllValues() const {
    std::vector<VALUE> values;
    for (const auto& e : by_value_) {
      values.push_back(e.first);
    }
    return values;
  }

  int getKeyMaxId() const {
    int maxId = -1;
    for (const auto& e : by_key_) {
      maxId = std::max(maxId, e.first.toInt());
    }
    return maxId;
  }

private:
  std::unordered_map<KEY, VALUE> by_key_;
  std::unordered_map<VALUE, KEY> by_value_;
};


using InstrUniv = K2V11<InstrId, std::string>;
using EngineUniv = K2V11<EngineId, std::string>;
using OrderMapUniv = K2V11<OrderHandle, long>;
}
