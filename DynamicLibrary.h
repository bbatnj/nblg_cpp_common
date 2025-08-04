#pragma once

#include <dlfcn.h>

#include <stdexcept>
#include <string>

#include "Macros.h"

namespace nblg {

  class DynamicLibrary {
  private:
    const char* const libPath_;
    void* libHandle_;

  public:
    DELETE_COPY_AND_ASSIGN(DynamicLibrary);
    DELETE_MOVE_AND_ASSIGN(DynamicLibrary);

    DynamicLibrary(const char* libPath)
        : libPath_(libPath) {
      libHandle_ = dlopen(libPath_, RTLD_LAZY);
      if (!libHandle_) {
        throw std::runtime_error("DynamicLibrary ctor failed: " + std::string(libPath_) + ", Error: " + dlerror());
      }
    }

    ~DynamicLibrary() {
      if (libHandle_ != nullptr) {
        dlclose(libHandle_);
      }
    }

    void* getFunc(const char* symbol) {
      void* func = dlsym(libHandle_, symbol);
      const char* error = dlerror();
      if (error != nullptr) {
        throw std::runtime_error("DynamicLibrary getFunc failed: "
          + std::string(libPath_)
          + " " + std::string(symbol)
          + ", Error: " + std::string(error));
      }

      return func;
    }

    void* getFunc(const char* symbol, const char* version) {
      void* func = dlvsym(libHandle_, symbol, version);
      const char* error = dlerror();
      if (error != nullptr) {
        throw std::runtime_error("DynamicLibrary getFunc failed: "
          + std::string(libPath_)
          + " " + std::string(symbol)
          + " " + std::string(version)
          + ", Error: " + std::string(error));
      }

      return func;
    }


  };

} // namespace nblg

