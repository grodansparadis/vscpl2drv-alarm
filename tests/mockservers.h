// mockservers.h
//
// Small servers for the channel tests (POSIX): an HTTP server and an SMTP
// server on 127.0.0.1 that record what they get, and a fake GSM modem on a
// pseudo terminal.
//

#ifndef VSCPL2DRV_ALARM_MOCKSERVERS_H
#define VSCPL2DRV_ALARM_MOCKSERVERS_H

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <util.h>
#else
#include <pty.h>
#endif

#include <atomic>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0 // macOS: SIGPIPE is ignored by the tests instead
#endif

namespace mock {

/// A listening socket on 127.0.0.1, any free port
inline int
listenLocal(int& port)
{
  int fd = ::socket(AF_INET, SOCK_STREAM, 0);
  int one = 1;
  setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
  sockaddr_in a{};
  a.sin_family      = AF_INET;
  a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  a.sin_port        = 0;
  ::bind(fd, reinterpret_cast<sockaddr*>(&a), sizeof(a));
  socklen_t len = sizeof(a);
  getsockname(fd, reinterpret_cast<sockaddr*>(&a), &len);
  port = ntohs(a.sin_port);
  ::listen(fd, 16);
  return fd;
}

inline bool
readLine(int fd, std::string& buf, std::string& line, int timeoutMs = 5000)
{
  for (;;) {
    const size_t nl = buf.find("\r\n");
    if (std::string::npos != nl) {
      line = buf.substr(0, nl);
      buf.erase(0, nl + 2);
      return true;
    }
    pollfd p{ fd, POLLIN, 0 };
    if (::poll(&p, 1, timeoutMs) <= 0) {
      return false;
    }
    char tmp[4096];
    const ssize_t n = ::recv(fd, tmp, sizeof(tmp), 0);
    if (n <= 0) {
      return false;
    }
    buf.append(tmp, static_cast<size_t>(n));
  }
}

inline void
sendAll(int fd, const std::string& s)
{
  size_t done = 0;
  while (done < s.size()) {
    const ssize_t n = ::send(fd, s.data() + done, s.size() - done, MSG_NOSIGNAL);
    if (n <= 0) {
      return;
    }
    done += static_cast<size_t>(n);
  }
}

class HttpServer {
public:
  struct Request {
    std::string method, path, body;
    std::map<std::string, std::string> headers; ///< Lower case names
  };

  HttpServer()
  {
    m_fd     = listenLocal(m_port);
    m_thread = std::thread([this] { run(); });
  }
  ~HttpServer()
  {
    m_stop = true;
    ::shutdown(m_fd, SHUT_RDWR);
    ::close(m_fd);
    m_thread.join();
  }
  std::string url(void) const { return "http://127.0.0.1:" + std::to_string(m_port); }

  /// The answer to the next requests
  void respond(int status, const std::string& body)
  {
    std::lock_guard<std::mutex> lk(m_mutex);
    m_status = status;
    m_body   = body;
  }
  std::vector<Request> requests(void)
  {
    std::lock_guard<std::mutex> lk(m_mutex);
    return m_requests;
  }
  void clear(void)
  {
    std::lock_guard<std::mutex> lk(m_mutex);
    m_requests.clear();
  }

private:
  void run(void)
  {
    while (!m_stop) {
      pollfd p{ m_fd, POLLIN, 0 };
      if (::poll(&p, 1, 100) <= 0) {
        continue;
      }
      const int c = ::accept(m_fd, nullptr, nullptr);
      if (c < 0) {
        continue;
      }
      handle(c);
      ::close(c);
    }
  }
  void handle(int c)
  {
    std::string buf, line;
    Request req;
    if (!readLine(c, buf, line)) {
      return;
    }
    const size_t s1 = line.find(' '), s2 = line.find(' ', s1 + 1);
    req.method      = line.substr(0, s1);
    req.path        = line.substr(s1 + 1, s2 - s1 - 1);
    while (readLine(c, buf, line) && !line.empty()) {
      const size_t colon = line.find(':');
      std::string name   = line.substr(0, colon);
      for (auto& ch : name) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
      }
      std::string value = line.substr(colon + 1);
      value.erase(0, value.find_first_not_of(' '));
      req.headers[name] = value;
    }
    const size_t length = req.headers.count("content-length") ? std::stoul(req.headers["content-length"]) : 0;
    while (buf.size() < length) {
      char tmp[4096];
      const ssize_t n = ::recv(c, tmp, sizeof(tmp), 0);
      if (n <= 0) {
        break;
      }
      buf.append(tmp, static_cast<size_t>(n));
    }
    req.body = buf.substr(0, length);
    int status;
    std::string body;
    {
      std::lock_guard<std::mutex> lk(m_mutex);
      m_requests.push_back(req);
      status = m_status;
      body   = m_body;
    }
    sendAll(c, "HTTP/1.1 " + std::to_string(status) + " X\r\nContent-Type: application/json\r\nContent-Length: " +
                 std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n" + body);
  }

  int m_fd   = -1;
  int m_port = 0;
  std::atomic<bool> m_stop{ false };
  std::thread m_thread;
  std::mutex m_mutex;
  int m_status       = 200;
  std::string m_body = "{\"ok\":true}";
  std::vector<Request> m_requests;
};

/// SMTP without TLS: records the envelope and the message
class SmtpServer {
public:
  struct Mail {
    std::string from;
    std::vector<std::string> to;
    std::string data;
    std::string auth;
  };
  SmtpServer()
  {
    m_fd     = listenLocal(m_port);
    m_thread = std::thread([this] { run(); });
  }
  ~SmtpServer()
  {
    m_stop = true;
    ::shutdown(m_fd, SHUT_RDWR);
    ::close(m_fd);
    m_thread.join();
  }
  int port(void) const { return m_port; }
  std::vector<Mail> mails(void)
  {
    std::lock_guard<std::mutex> lk(m_mutex);
    return m_mails;
  }

private:
  void run(void)
  {
    while (!m_stop) {
      pollfd p{ m_fd, POLLIN, 0 };
      if (::poll(&p, 1, 100) <= 0) {
        continue;
      }
      const int c = ::accept(m_fd, nullptr, nullptr);
      if (c < 0) {
        continue;
      }
      handle(c);
      ::close(c);
    }
  }
  void handle(int c)
  {
    std::string buf, line;
    Mail m;
    sendAll(c, "220 mock ESMTP\r\n");
    while (readLine(c, buf, line)) {
      std::string up = line.substr(0, 10);
      for (auto& ch : up) {
        ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
      }
      if ((0 == up.rfind("EHLO", 0)) || (0 == up.rfind("HELO", 0))) {
        sendAll(c, "250-mock\r\n250-AUTH PLAIN LOGIN\r\n250 8BITMIME\r\n");
      }
      else if (0 == up.rfind("AUTH", 0)) {
        // "AUTH PLAIN <b64>" or "AUTH PLAIN" then the credentials
        m.auth = line;
        if (std::string::npos == line.find(' ', 5)) {
          sendAll(c, "334 \r\n");
          if (!readLine(c, buf, line)) {
            return;
          }
          m.auth += " " + line;
        }
        sendAll(c, "235 ok\r\n");
      }
      else if (0 == up.rfind("MAIL FROM", 0)) {
        m.from = line.substr(10);
        sendAll(c, "250 ok\r\n");
      }
      else if (0 == up.rfind("RCPT TO", 0)) {
        m.to.push_back(line.substr(8));
        sendAll(c, "250 ok\r\n");
      }
      else if (0 == up.rfind("DATA", 0)) {
        sendAll(c, "354 go\r\n");
        while (readLine(c, buf, line) && ("." != line)) {
          m.data += line + "\n";
        }
        {
          std::lock_guard<std::mutex> lk(m_mutex);
          m_mails.push_back(m);
        }
        sendAll(c, "250 queued\r\n");
      }
      else if (0 == up.rfind("QUIT", 0)) {
        sendAll(c, "221 bye\r\n");
        return;
      }
      else {
        sendAll(c, "250 ok\r\n");
      }
    }
  }
  int m_fd   = -1;
  int m_port = 0;
  std::atomic<bool> m_stop{ false };
  std::thread m_thread;
  std::mutex m_mutex;
  std::vector<Mail> m_mails;
};

/// A GSM modem on a pseudo terminal: answers AT commands in text mode
class FakeModem {
public:
  FakeModem(bool needPin = false, bool failSend = false)
    : m_needPin(needPin)
    , m_failSend(failSend)
  {
    char name[256] = { 0 };
    if (0 != openpty(&m_master, &m_slave, name, nullptr, nullptr)) {
      throw std::runtime_error("openpty failed");
    }
    m_name   = name;
    m_thread = std::thread([this] { run(); });
  }
  ~FakeModem()
  {
    m_stop = true;
    m_thread.join();
    ::close(m_master);
    ::close(m_slave);
  }
  const std::string& port(void) const { return m_name; }
  std::vector<std::string> commands(void)
  {
    std::lock_guard<std::mutex> lk(m_mutex);
    return m_commands;
  }
  std::vector<std::pair<std::string, std::string>> sms(void)
  {
    std::lock_guard<std::mutex> lk(m_mutex);
    return m_sms;
  }

private:
  void reply(const std::string& s) { (void)!::write(m_master, s.data(), s.size()); }
  void run(void)
  {
    std::string buf;
    std::string to;
    bool inText = false;
    while (!m_stop) {
      pollfd p{ m_master, POLLIN, 0 };
      if (::poll(&p, 1, 50) <= 0) {
        continue;
      }
      char tmp[512];
      const ssize_t n = ::read(m_master, tmp, sizeof(tmp));
      if (n <= 0) {
        continue;
      }
      buf.append(tmp, static_cast<size_t>(n));
      for (;;) {
        if (inText) {
          const size_t z = buf.find('\x1a');
          if (std::string::npos == z) {
            break;
          }
          {
            std::lock_guard<std::mutex> lk(m_mutex);
            m_sms.emplace_back(to, buf.substr(0, z));
          }
          buf.erase(0, z + 1);
          inText = false;
          reply(m_failSend ? "\r\n+CMS ERROR: 500\r\n" : "\r\n+CMGS: 17\r\n\r\nOK\r\n");
          continue;
        }
        const size_t cr = buf.find('\r');
        if (std::string::npos == cr) {
          break;
        }
        const std::string cmd = buf.substr(0, cr);
        buf.erase(0, cr + 1);
        {
          std::lock_guard<std::mutex> lk(m_mutex);
          m_commands.push_back(cmd);
        }
        if ("AT+CPIN?" == cmd) {
          reply(m_needPin ? "\r\n+CPIN: SIM PIN\r\n\r\nOK\r\n" : "\r\n+CPIN: READY\r\n\r\nOK\r\n");
        }
        else if (0 == cmd.rfind("AT+CPIN=", 0)) {
          m_needPin = false;
          reply("\r\nOK\r\n");
        }
        else if (0 == cmd.rfind("AT+CMGS=", 0)) {
          to     = cmd.substr(9, cmd.size() - 10);
          inText = true;
          reply("\r\n> ");
        }
        else if (0 == cmd.rfind("AT", 0)) {
          reply("\r\nOK\r\n");
        }
      }
    }
  }
  int m_master = -1, m_slave = -1;
  std::string m_name;
  bool m_needPin, m_failSend;
  std::atomic<bool> m_stop{ false };
  std::thread m_thread;
  std::mutex m_mutex;
  std::vector<std::string> m_commands;
  std::vector<std::pair<std::string, std::string>> m_sms;
};

} // namespace mock

#endif
