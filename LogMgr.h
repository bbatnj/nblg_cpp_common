#pragma once

#ifdef USE_SHENNONG
  #include <shennong/logger/logger.h>
#else
  #define QUILL_COMPILE_ACTIVE_LOG_LEVEL QUILL_COMPILE_ACTIVE_LOG_LEVEL_INFO
  #define QUILL_DISABLE_NON_PREFIXED_MACROS
  #include "quill/Backend.h"
  #include "quill/Frontend.h"
  #include "quill/LogMacros.h"
  #include "quill/Logger.h"
  #include "quill/sinks/RotatingFileSink.h"
  #include "quill/sinks/ConsoleSink.h"

  #define LOG_DEBUG(fmt, ...) QUILL_LOG_DEBUG(logger_, fmt, ##__VA_ARGS__)
  #define LOG_INFO(fmt, ...) QUILL_LOG_INFO(logger_, fmt, ##__VA_ARGS__)
  #define LOG_WARN(fmt, ...) QUILL_LOG_WARNING(logger_, fmt, ##__VA_ARGS__)
  #define LOG_ERROR(fmt, ...) QUILL_LOG_ERROR(logger_, fmt, ##__VA_ARGS__)
#endif

namespace nblg {

namespace logging {

#ifdef USE_SHENNONG

using Logger = shennong::logging::Logger;

inline Logger* pGlobalLogger{};

inline void initializeLogger(Logger* existLogger) {
  pGlobalLogger = existLogger;
}

inline Logger* getLogger() {
  return pGlobalLogger;
}

#else



using Logger = quill::Logger;

inline constexpr char QuillMainLoggerName[] = "main";

inline Logger* getLogger() {
  static Logger* logger = quill::Frontend::create_or_get_logger(QuillMainLoggerName);
  return logger;
}

inline void initializeLogger(const std::string& logPath, size_t logQueueSize, size_t autoFlushIntervalSeconds=0) {
  if (autoFlushIntervalSeconds == 0) {
    quill::Backend::start();
  } else {
    quill::BackendOptions backendOptions;
    backendOptions.sink_min_flush_interval = std::chrono::seconds{autoFlushIntervalSeconds};
    quill::Backend::start(backendOptions);
  }

  size_t maxFileSize = 1024ULL * 1024 * 1024 * 512; // 512 GB
  quill::RotatingFileSinkConfig cfg;
  cfg.set_open_mode('w');
  cfg.set_filename_append_option(quill::FilenameAppendOption::None);
  //cfg.set_rotation_time_daily("00:00");
  cfg.set_rotation_max_file_size(maxFileSize);
  quill::PatternFormatterOptions pattern(
    "%(time) %(log_level) %(message)",
    "%Y%m%d %H:%M:%S.%Qus");

  if (logPath == "")
  {
    auto sink
    = quill::Frontend::create_or_get_sink<quill::ConsoleSink>("ConsoleLogger", quill::ConsoleSink::ColourMode::Automatic);
    quill::Frontend::create_or_get_logger(QuillMainLoggerName, std::move(sink), pattern);
  }
  else
  {
    auto sink = quill::Frontend::create_or_get_sink<quill::RotatingFileSink>(logPath, cfg);
    quill::Frontend::create_or_get_logger(QuillMainLoggerName, std::move(sink), pattern);
  }
}

inline void finalizeLogger() {
  auto logger = getLogger();
  logger->flush_log();
  quill::Frontend::remove_logger(logger);
  quill::Backend::stop();
}


#endif

} // namespace logging

} // namespace nblg

