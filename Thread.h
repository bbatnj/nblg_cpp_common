#pragma once

#include "Macros.h"
#include <stdexcept>
#include <thread>
#include <sched.h>

namespace nblg {

  class Thread {
  public:
    static Thread* create(bool loop = true, bool join = true) {
      auto th = new Thread;
      th->loop = loop;
      th->join = join;
      return th;
    }

    static void free(Thread* th) {
      if (th) {
        th->stop();
        delete th;
      }
    }

    template<typename Func>
    void start(const Func& func) {
      if (running.load()) return;
      if (loop) {
        runThread = std::thread([this, func] {
          running.store(true);
          while (running.load()) {
            func();
          }
        });
      } else {
        runThread = std::thread([this, func] {
          running.store(true);
          func();
        });
      }
    }

    void stop() {
      if (!running.load()) return;
      running.store(false);
      if (join) {
        runThread.join();
      }
    }

    void setAffinity(int cpuId) {
      cpu_set_t cpuset;
      CPU_ZERO(&cpuset);
      CPU_SET(cpuId, &cpuset);
      int rc = pthread_setaffinity_np(runThread.native_handle(), sizeof(cpu_set_t), &cpuset);
      if (rc != 0) {
        throw std::runtime_error("Thread::setAffinity error calling pthread_setaffinity_np rc=" + std::to_string(rc));
      }
    }

  private:
    Thread() = default;
    ~Thread() = default;
 
  private:
    std::thread runThread;
    std::atomic_bool running = false;
    bool loop = false;
    bool join = true;
  };


  class ThreadMgr {
  public:
    ThreadMgr() = default;
    DELETE_COPY_AND_ASSIGN(ThreadMgr);
    DELETE_MOVE_AND_ASSIGN(ThreadMgr);

    ~ThreadMgr() {
      free();
    }

    template<typename... Args>
    Thread* createThread(Args... args) {
      Thread* th = Thread::create(args...);
      threads.emplace_back(th);
      return th;
    }

    void free() {
      if (!threads.empty()) {
        for (auto rit = threads.rbegin(); rit != threads.rend(); ++rit) {
          Thread::free(*rit);
        }
        threads.clear();
      }
    }

  private:
    std::vector<Thread*> threads;
  };

}

