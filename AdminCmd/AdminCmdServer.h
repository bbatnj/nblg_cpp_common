#pragma once

#include "LogMgr.h"
#include "TcpServer.h"

#include "nlohmann/json.hpp"

#include <iostream>
#include <thread>


namespace nblg {

class AdminCmdServer final : public TcpServer {
private:
  logging::Logger* logger_;

  using CallbackFunc = std::function<bool(const nlohmann::json&)>;
  CallbackFunc func_;

public:
  AdminCmdServer(int port, const CallbackFunc& func)
      : TcpServer(port),
        logger_(logging::getLogger()), func_(func) {
  }

  void loop() override {
    int fd = TcpServer::accept();
    if (fd < 0) {
      fmt::print("=============== AdminCmdServer accept fd={}\n", fd);
      LOG_ERROR("AdminCmdServer accept fd={}", fd);
      return;
    }

    constexpr int len = 8192;
    char buf[len];
    int bytes = ::read(fd, buf, len - 1);
    if (bytes < 0 || bytes >= len) {
      fmt::print("=============== AdminCmdServer read from client error: bytes={}\n", bytes);
      LOG_ERROR("AdminCmdServer read from client error: bytes={}", bytes);
      return;
    }
    buf[bytes] = '\0';
    fmt::print("AdminCmdServer recv cmd {} bytes:{}\n", strlen(buf), buf);
    LOG_INFO("AdminCmdServer recv cmd {} bytes:{}", strlen(buf), buf);

    std::string resp;
    try {
      nlohmann::json node = nlohmann::json::parse(buf);
      bool ret = func_(node);
      resp = ret ? "successful" : "failed";
    } catch (const std::exception& e) {
      LOG_ERROR("AdminCmdServer parse json error: {}", e.what());
      resp = e.what();
    }

    ::send(fd, resp.c_str(), resp.size(), 0);
    ::close(fd);

    fmt::print("=============== AdminCmdServer loop done\n");
  }

};

} //end namespace nblg

