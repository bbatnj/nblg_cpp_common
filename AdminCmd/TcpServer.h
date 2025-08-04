#pragma once

#include <arpa/inet.h>
#include <unistd.h>

#include <iostream>

namespace nblg {

class TcpServer {
protected:
  int port_;
  int server_fd_ = -1;
  struct sockaddr_in addr_;
  const int addrlen_;

public:
  TcpServer(int port)
      : port_(port), addrlen_(sizeof(addr_)) {
    addr_.sin_family = AF_INET;
    addr_.sin_addr.s_addr = INADDR_ANY;
    addr_.sin_port = ::htons(port);
  }

  virtual ~TcpServer() {
    stop();
  }

  virtual void start() {
    server_fd_ = ::socket(AF_INET, SOCK_STREAM, 0);
    if (server_fd_ < 0) {
      throw std::runtime_error("Socket creation failed");
    }

    if (::bind(server_fd_, (struct sockaddr*)&addr_, addrlen_) < 0) {
      ::close(server_fd_);
      throw std::runtime_error("Binding failed");
    }

    if (::listen(server_fd_, 1) < 0) {
      throw std::runtime_error("Listening failed");
    }
  }

  virtual void stop() {
    ::close(server_fd_);
    server_fd_ = -1;
  }

  virtual void loop () = 0;

protected:
  int accept() {
    return ::accept(server_fd_, nullptr, nullptr); // blocking
  }

};

} //end namespace nblg

