#pragma once

#include "Macros.h"
#include <boost/lockfree/queue.hpp>
#include <memory>
#include <stdexcept>

namespace nblg {

  template<typename T>
  class MPSCQueue final {
  public:
    DELETE_COPY_AND_ASSIGN(MPSCQueue);

    MPSCQueue(int size)
      : size_(size),
        q_(size) {
    }

  // MPSCQueue::Reader
  class Reader {
  public:
    Reader(MPSCQueue& holder)
      : holder_(holder) {
      if (holder.hasReader_)
        throw std::runtime_error("MPSCQueue already has a reader");
      holder.hasReader_ = true;
    }

    bool read(T& result) const {
      auto ret = holder_.q_.pop(result);
      return ret;
    }

  private:
    MPSCQueue& holder_;
  };

  std::unique_ptr<Reader> getReader() {
    return std::make_unique<Reader>(*this);
  }

  // MPSCQueue::Writer
  class Writer {
  public:
    Writer(MPSCQueue& holder)
      : holder_(holder) {
    }

    void write(const T& t) {
      holder_.q_.push(t);
    }

  private:
    MPSCQueue& holder_;
  };

  std::unique_ptr<Writer> getWriter() {
    return std::make_unique<Writer>(*this);
  }

  private:
    size_t size_;
    boost::lockfree::queue<T> q_;
    bool hasReader_ = false;
  };

  using OrderQueue = MPSCQueue<nblg::Order>;

} // nblg

