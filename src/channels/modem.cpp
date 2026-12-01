// modem.cpp
//
// This file is part of the VSCP (https://www.vscp.org)
//
// The MIT License (MIT)
//
// Copyright © 2000-2026 Ake Hedman, the VSCP Project <info@vscp.org>
//
// Permission is hereby granted, free of charge, to any person obtaining a copy
// of this software and associated documentation files (the "Software"), to deal
// in the Software without restriction, including without limitation the rights
// to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
// copies of the Software, and to permit persons to whom the Software is
// furnished to do so, subject to the following conditions:
//
// The above copyright notice and this permission notice shall be included in all
// copies or substantial portions of the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
// IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
// FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
// AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
// LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
// SOFTWARE.
//
// SMS through a GSM modem on a serial port (USB modems, SIM800/SIM7600,
// Huawei sticks in modem mode ...) with AT commands in text mode.
//

#include "channel.h"

#include <chrono>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>

#ifdef _WIN32
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <poll.h>
#include <termios.h>
#include <unistd.h>
#endif

namespace vscpalarm {

namespace {

class SerialPort {
public:
  SerialPort(const std::string& port, long baud)
  {
#ifdef _WIN32
    const std::string path = (0 == port.rfind("\\\\.\\", 0)) ? port : "\\\\.\\" + port;
    m_h = CreateFileA(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    if (INVALID_HANDLE_VALUE == m_h) {
      throw ChannelError("modem: can not open " + port);
    }
    DCB dcb{};
    dcb.DCBlength = sizeof(dcb);
    GetCommState(m_h, &dcb);
    dcb.BaudRate    = static_cast<DWORD>(baud);
    dcb.ByteSize    = 8;
    dcb.Parity      = NOPARITY;
    dcb.StopBits    = ONESTOPBIT;
    dcb.fBinary     = TRUE;
    dcb.fDtrControl = DTR_CONTROL_ENABLE;
    dcb.fRtsControl = RTS_CONTROL_ENABLE;
    if (!SetCommState(m_h, &dcb)) {
      CloseHandle(m_h);
      throw ChannelError("modem: can not set up " + port);
    }
    COMMTIMEOUTS t{};
    t.ReadIntervalTimeout        = MAXDWORD;
    t.ReadTotalTimeoutMultiplier = MAXDWORD;
    t.ReadTotalTimeoutConstant   = 100; // ms
    t.WriteTotalTimeoutConstant  = 2000;
    SetCommTimeouts(m_h, &t);
#else
    m_fd = ::open(port.c_str(), O_RDWR | O_NOCTTY | O_NONBLOCK);
    if (m_fd < 0) {
      throw ChannelError("modem: can not open " + port + ": " + std::strerror(errno));
    }
    termios tio{};
    tcgetattr(m_fd, &tio);
    cfmakeraw(&tio);
    tio.c_cflag |= CLOCAL | CREAD;
    tio.c_cflag &= ~CRTSCTS;
    const speed_t speed = toSpeed(baud);
    cfsetispeed(&tio, speed);
    cfsetospeed(&tio, speed);
    if (0 != tcsetattr(m_fd, TCSANOW, &tio)) {
      ::close(m_fd);
      throw ChannelError("modem: can not set up " + port + ": " + std::strerror(errno));
    }
    tcflush(m_fd, TCIOFLUSH);
#endif
  }

  ~SerialPort()
  {
#ifdef _WIN32
    CloseHandle(m_h);
#else
    ::close(m_fd);
#endif
  }

  void write(const std::string& s)
  {
#ifdef _WIN32
    DWORD written = 0;
    if (!WriteFile(m_h, s.data(), static_cast<DWORD>(s.size()), &written, nullptr) || (written != s.size())) {
      throw ChannelError("modem: write failed");
    }
#else
    size_t done = 0;
    while (done < s.size()) {
      const ssize_t n = ::write(m_fd, s.data() + done, s.size() - done);
      if (n > 0) {
        done += static_cast<size_t>(n);
      }
      else if ((n < 0) && (EAGAIN != errno) && (EINTR != errno)) {
        throw ChannelError(std::string("modem: write failed: ") + std::strerror(errno));
      }
      else {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
      }
    }
#endif
  }

  /// Read until one of the texts is seen or the timeout passes; all read text
  std::string readUntil(const std::vector<std::string>& any, long timeoutMs)
  {
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    std::string got;
    while (std::chrono::steady_clock::now() < end) {
      char buf[256];
#ifdef _WIN32
      DWORD n = 0;
      if (!ReadFile(m_h, buf, sizeof(buf), &n, nullptr)) {
        throw ChannelError("modem: read failed");
      }
#else
      pollfd pfd{ m_fd, POLLIN, 0 };
      ssize_t n = 0;
      if (::poll(&pfd, 1, 100) > 0) {
        n = ::read(m_fd, buf, sizeof(buf));
        if ((n < 0) && (EAGAIN != errno) && (EINTR != errno)) {
          throw ChannelError(std::string("modem: read failed: ") + std::strerror(errno));
        }
      }
#endif
      if (n > 0) {
        got.append(buf, static_cast<size_t>(n));
        for (const auto& a : any) {
          if (std::string::npos != got.find(a)) {
            return got;
          }
        }
      }
    }
    return got;
  }

private:
#ifdef _WIN32
  HANDLE m_h = INVALID_HANDLE_VALUE;
#else
  int m_fd = -1;
  static speed_t toSpeed(long baud)
  {
    switch (baud) {
      case 9600:
        return B9600;
      case 19200:
        return B19200;
      case 38400:
        return B38400;
      case 57600:
        return B57600;
      case 115200:
        return B115200;
#ifdef B230400
      case 230400:
        return B230400;
#endif
#ifdef B460800
      case 460800:
        return B460800;
#endif
#ifdef B921600
      case 921600:
        return B921600;
#endif
      default:
        throw ChannelError("modem: unsupported baud rate " + std::to_string(baud), false);
    }
  }
#endif
};

/// UTF-8 to the ASCII a modem in text mode takes: common letters without
/// their accents, other characters as '?'
std::string
toModemText(const std::string& s, size_t maxLength)
{
  struct Map {
    uint32_t cp;
    const char* ascii;
  };
  static const Map maps[] = {
    { 0xe5, "a" },  { 0xe4, "a" },  { 0xe0, "a" },  { 0xe1, "a" },  { 0xe2, "a" }, { 0xe3, "a" },  { 0xc5, "A" },
    { 0xc4, "A" },  { 0xc0, "A" },  { 0xc1, "A" },  { 0xf6, "o" },  { 0xf8, "o" }, { 0xf3, "o" },  { 0xf2, "o" },
    { 0xf4, "o" },  { 0xd6, "O" },  { 0xd8, "O" },  { 0xe9, "e" },  { 0xe8, "e" }, { 0xea, "e" },  { 0xeb, "e" },
    { 0xc9, "E" },  { 0xfc, "u" },  { 0xfa, "u" },  { 0xdc, "U" },  { 0xed, "i" }, { 0xef, "i" },  { 0xf1, "n" },
    { 0xe7, "c" },  { 0xdf, "ss" }, { 0xe6, "ae" }, { 0xc6, "AE" }, { 0xb0, "deg" }, { 0x2013, "-" }, { 0x2014, "-" },
    { 0x2026, "..." }, { 0x20ac, "EUR" },
  };
  std::string out;
  for (size_t i = 0; (i < s.size()) && (out.size() < maxLength);) {
    const unsigned char c = static_cast<unsigned char>(s[i]);
    uint32_t cp           = c;
    size_t len            = 1;
    if (c >= 0xf0) {
      len = 4;
      cp  = c & 0x07;
    }
    else if (c >= 0xe0) {
      len = 3;
      cp  = c & 0x0f;
    }
    else if (c >= 0xc0) {
      len = 2;
      cp  = c & 0x1f;
    }
    for (size_t k = 1; (k < len) && (i + k < s.size()); k++) {
      cp = (cp << 6) | (static_cast<unsigned char>(s[i + k]) & 0x3f);
    }
    i += len;
    if ((cp >= 0x20) && (cp < 0x7f)) {
      out += static_cast<char>(cp);
    }
    else if (('\n' == cp) || ('\r' == cp)) {
      out += '\n';
    }
    else {
      const char* a = "?";
      for (const auto& m : maps) {
        if (m.cp == cp) {
          a = m.ascii;
        }
      }
      out += a;
    }
  }
  return out.substr(0, maxLength);
}

class ModemChannel : public Channel {
public:
  explicit ModemChannel(const ChannelConfig& cfg)
    : Channel(cfg)
  {
    m_port    = setting(cfg, "port", "", true);
    m_baud    = numberSetting(cfg, "baud", 115200);
    m_pin     = setting(cfg, "pin");
    m_to      = recipients(cfg, "to");
    m_charset = setting(cfg, "charset", "IRA");
    m_timeout = numberSetting(cfg, "timeout", 60);
    m_maxLength = static_cast<size_t>(numberSetting(cfg, "max-length", 160));
    const auto& s = cfg.settings;
    if (s.contains("init")) {
      for (const auto& c : s["init"]) {
        if (!c.is_string()) {
          throw std::runtime_error("channels." + cfg.name + ".init must be AT commands (strings)");
        }
        m_init.push_back(c.get<std::string>());
      }
    }
  }

  void send(const Message& msg) override
  {
    std::lock_guard<std::mutex> lk(m_mutex); // One message at a time on the port
    SerialPort port(m_port, m_baud);

    // The modem answers (also after garbage from before)
    bool alive = false;
    for (int i = 0; (i < 3) && !alive; i++) {
      alive = command(port, "AT", 2000);
    }
    if (!alive) {
      throw ChannelError("modem on " + m_port + " does not answer AT");
    }
    command(port, "ATE0", 2000); // No echo
    if (!m_pin.empty()) {
      port.write("AT+CPIN?\r");
      const std::string r = port.readUntil({ "OK", "ERROR" }, 5000);
      if (std::string::npos != r.find("SIM PIN")) {
        if (!command(port, "AT+CPIN=\"" + m_pin + "\"", 10000)) {
          throw ChannelError("modem: the SIM PIN was not accepted", false);
        }
        std::this_thread::sleep_for(std::chrono::seconds(5)); // Registering in the network
      }
    }
    for (const auto& c : m_init) {
      if (!command(port, c, 10000)) {
        throw ChannelError("modem: " + c + " failed");
      }
    }
    if (!command(port, "AT+CMGF=1", 5000)) {
      throw ChannelError("modem: text mode (AT+CMGF=1) is not supported", false);
    }
    command(port, "AT+CSCS=\"" + m_charset + "\"", 5000); // Not every modem has it

    const std::string text = toModemText(msg.text, m_maxLength);
    for (const auto& to : m_to) {
      port.write("AT+CMGS=\"" + to + "\"\r");
      std::string r = port.readUntil({ ">", "ERROR" }, 10000);
      if (std::string::npos == r.find('>')) {
        port.write(std::string(1, '\x1b')); // Cancel
        throw ChannelError("modem: no prompt for the SMS to " + to + ": " + oneLine(r));
      }
      port.write(text + "\x1a"); // Ctrl-Z sends it
      r = port.readUntil({ "\r\nOK", "ERROR" }, m_timeout * 1000);
      if ((std::string::npos == r.find("+CMGS")) || (std::string::npos != r.find("ERROR"))) {
        throw ChannelError("modem: the SMS to " + to + " was not sent: " + oneLine(r));
      }
    }
  }

private:
  bool command(SerialPort& port, const std::string& cmd, long timeoutMs)
  {
    port.write(cmd + "\r");
    const std::string r = port.readUntil({ "OK\r", "OK\n", "ERROR" }, timeoutMs);
    return (std::string::npos != r.find("OK")) && (std::string::npos == r.find("ERROR"));
  }

  static std::string oneLine(std::string s)
  {
    for (auto& c : s) {
      if (('\r' == c) || ('\n' == c)) {
        c = ' ';
      }
    }
    return s.empty() ? "no answer" : s;
  }

  std::string m_port, m_pin, m_charset;
  long m_baud    = 115200;
  long m_timeout = 60;
  size_t m_maxLength = 160;
  std::vector<std::string> m_to, m_init;
  std::mutex m_mutex;
};

} // namespace

std::unique_ptr<Channel>
makeModemChannel(const ChannelConfig& cfg)
{
  return std::make_unique<ModemChannel>(cfg);
}

} // namespace vscpalarm
