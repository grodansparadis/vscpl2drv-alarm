// http.cpp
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

#include "http.h"
#include "channel.h"

#include <curl/curl.h>

#include <chrono>
#include <cstring>
#include <ctime>
#include <memory>
#include <mutex>
#include <random>

namespace vscpalarm {

namespace {

void
globalInit(void)
{
  static std::once_flag once;
  std::call_once(once, [] { curl_global_init(CURL_GLOBAL_DEFAULT); });
}

size_t
collect(char* ptr, size_t size, size_t n, void* user)
{
  auto* out = static_cast<std::string*>(user);
  out->append(ptr, size * n);
  if (out->size() > 1024 * 1024) {
    return 0; // Enough
  }
  return size * n;
}

struct Curl {
  CURL* h            = nullptr;
  curl_slist* list   = nullptr;
  curl_slist* rcpts  = nullptr;
  Curl()
  {
    globalInit();
    h = curl_easy_init();
    if (nullptr == h) {
      throw ChannelError("curl_easy_init failed");
    }
  }
  ~Curl()
  {
    curl_slist_free_all(list);
    curl_slist_free_all(rcpts);
    curl_easy_cleanup(h);
  }
};

} // namespace

HttpResponse
httpSend(const HttpRequest& req)
{
  Curl c;
  HttpResponse resp;
  char err[CURL_ERROR_SIZE] = { 0 };
  curl_easy_setopt(c.h, CURLOPT_URL, req.url.c_str());
  curl_easy_setopt(c.h, CURLOPT_ERRORBUFFER, err);
  curl_easy_setopt(c.h, CURLOPT_NOSIGNAL, 1L);
  curl_easy_setopt(c.h, CURLOPT_TIMEOUT, req.timeout);
  curl_easy_setopt(c.h, CURLOPT_CONNECTTIMEOUT, std::min(req.timeout, 15L));
  curl_easy_setopt(c.h, CURLOPT_USERAGENT, "vscpl2drv-alarm");
  curl_easy_setopt(c.h, CURLOPT_WRITEFUNCTION, collect);
  curl_easy_setopt(c.h, CURLOPT_WRITEDATA, &resp.body);
  curl_easy_setopt(c.h, CURLOPT_FOLLOWLOCATION, 0L);
  if (!req.tlsVerify) {
    curl_easy_setopt(c.h, CURLOPT_SSL_VERIFYPEER, 0L);
    curl_easy_setopt(c.h, CURLOPT_SSL_VERIFYHOST, 0L);
  }
  if (!req.user.empty()) {
    curl_easy_setopt(c.h, CURLOPT_HTTPAUTH, CURLAUTH_BASIC);
    curl_easy_setopt(c.h, CURLOPT_USERNAME, req.user.c_str());
    curl_easy_setopt(c.h, CURLOPT_PASSWORD, req.password.c_str());
  }
  for (const auto& h : req.headers) {
    c.list = curl_slist_append(c.list, h.c_str());
  }
  // No "Expect: 100-continue" pause for larger bodies
  c.list = curl_slist_append(c.list, "Expect:");
  curl_easy_setopt(c.h, CURLOPT_HTTPHEADER, c.list);
  if ("GET" == req.method) {
    curl_easy_setopt(c.h, CURLOPT_HTTPGET, 1L);
  }
  else {
    curl_easy_setopt(c.h, CURLOPT_POSTFIELDS, req.body.c_str());
    curl_easy_setopt(c.h, CURLOPT_POSTFIELDSIZE, static_cast<long>(req.body.size()));
    if ("POST" != req.method) {
      curl_easy_setopt(c.h, CURLOPT_CUSTOMREQUEST, req.method.c_str());
    }
  }
  const CURLcode rc = curl_easy_perform(c.h);
  if (CURLE_OK != rc) {
    throw ChannelError(std::string(*err ? err : curl_easy_strerror(rc)));
  }
  curl_easy_getinfo(c.h, CURLINFO_RESPONSE_CODE, &resp.status);
  return resp;
}

HttpResponse
httpSendOk(const HttpRequest& req, const std::string& what)
{
  HttpResponse resp = httpSend(req);
  if ((resp.status < 200) || (resp.status > 299)) {
    std::string body = resp.body.substr(0, 300);
    for (auto& ch : body) {
      if (('\n' == ch) || ('\r' == ch)) {
        ch = ' ';
      }
    }
    const bool retry = (resp.status >= 500) || (408 == resp.status) || (429 == resp.status);
    throw ChannelError(what + ": HTTP " + std::to_string(resp.status) + (body.empty() ? "" : ": " + body), retry);
  }
  return resp;
}

namespace {

/// RFC 2047 encoded word for a header with non-ASCII text
std::string
encodeHeader(const std::string& s)
{
  bool ascii = true;
  for (const unsigned char c : s) {
    if ((c >= 0x80) || (c < 0x20)) {
      ascii = false;
    }
  }
  if (ascii) {
    return s;
  }
  static const char b64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string out;
  size_t i = 0;
  for (; i + 2 < s.size(); i += 3) {
    const uint32_t n = (uint8_t(s[i]) << 16) | (uint8_t(s[i + 1]) << 8) | uint8_t(s[i + 2]);
    out += b64[(n >> 18) & 63];
    out += b64[(n >> 12) & 63];
    out += b64[(n >> 6) & 63];
    out += b64[n & 63];
  }
  if (i + 1 == s.size()) {
    const uint32_t n = uint8_t(s[i]) << 16;
    out += b64[(n >> 18) & 63];
    out += b64[(n >> 12) & 63];
    out += "==";
  }
  else if (i + 2 == s.size()) {
    const uint32_t n = (uint8_t(s[i]) << 16) | (uint8_t(s[i + 1]) << 8);
    out += b64[(n >> 18) & 63];
    out += b64[(n >> 12) & 63];
    out += b64[(n >> 6) & 63];
    out += '=';
  }
  return "=?UTF-8?B?" + out + "?=";
}

std::string
rfc2822Date(void)
{
  const std::time_t t = std::time(nullptr);
  std::tm tm{};
#ifdef _WIN32
  gmtime_s(&tm, &t);
#else
  gmtime_r(&t, &tm);
#endif
  char buf[64];
  std::strftime(buf, sizeof(buf), "%a, %d %b %Y %H:%M:%S +0000", &tm);
  return buf;
}

/// "Name <a@b>" or "a@b" -> "<a@b>"
std::string
angleAddress(const std::string& a)
{
  const size_t lt = a.find('<');
  const size_t gt = a.find('>', lt);
  if ((std::string::npos != lt) && (std::string::npos != gt)) {
    return a.substr(lt, gt - lt + 1);
  }
  return "<" + a + ">";
}

struct Payload {
  std::string data;
  size_t pos = 0;
};

size_t
readPayload(char* ptr, size_t size, size_t n, void* user)
{
  auto* p          = static_cast<Payload*>(user);
  const size_t len = std::min(size * n, p->data.size() - p->pos);
  std::memcpy(ptr, p->data.data() + p->pos, len);
  p->pos += len;
  return len;
}

} // namespace

void
mailSend(const MailRequest& req)
{
  Curl c;
  char err[CURL_ERROR_SIZE] = { 0 };

  // The message: headers, then the text with CRLF line ends
  std::string to;
  for (const auto& r : req.to) {
    to += (to.empty() ? "" : ", ") + r;
  }
  static std::mt19937_64 rng(std::random_device{}());
  const std::string domain = req.from.substr(req.from.find('@') + 1);
  Payload payload;
  payload.data = "Date: " + rfc2822Date() + "\r\n" + "From: " + req.from + "\r\n" + "To: " + to + "\r\n" +
                 "Subject: " + encodeHeader(req.subject) + "\r\n" + "Message-ID: <" + std::to_string(rng()) +
                 ".vscpl2drv-alarm@" + domain.substr(0, domain.find('>')) + ">\r\n" + "MIME-Version: 1.0\r\n" +
                 "Content-Type: text/plain; charset=UTF-8\r\n" + "Content-Transfer-Encoding: 8bit\r\n" +
                 "X-Mailer: vscpl2drv-alarm\r\n\r\n";
  for (size_t i = 0; i < req.text.size(); i++) {
    if ('\n' == req.text[i]) {
      if ((0 == i) || ('\r' != req.text[i - 1])) {
        payload.data += '\r';
      }
    }
    payload.data += req.text[i];
  }
  payload.data += "\r\n";

  curl_easy_setopt(c.h, CURLOPT_URL, req.url.c_str());
  curl_easy_setopt(c.h, CURLOPT_ERRORBUFFER, err);
  curl_easy_setopt(c.h, CURLOPT_NOSIGNAL, 1L);
  curl_easy_setopt(c.h, CURLOPT_TIMEOUT, req.timeout);
  curl_easy_setopt(c.h, CURLOPT_CONNECTTIMEOUT, std::min(req.timeout, 15L));
  if (!req.user.empty()) {
    curl_easy_setopt(c.h, CURLOPT_USERNAME, req.user.c_str());
    curl_easy_setopt(c.h, CURLOPT_PASSWORD, req.password.c_str());
  }
  if (req.startTls && (0 == req.url.rfind("smtp://", 0))) {
    curl_easy_setopt(c.h, CURLOPT_USE_SSL, static_cast<long>(CURLUSESSL_ALL));
  }
  if (!req.tlsVerify) {
    curl_easy_setopt(c.h, CURLOPT_SSL_VERIFYPEER, 0L);
    curl_easy_setopt(c.h, CURLOPT_SSL_VERIFYHOST, 0L);
  }
  const std::string from = angleAddress(req.from);
  curl_easy_setopt(c.h, CURLOPT_MAIL_FROM, from.c_str());
  for (const auto& r : req.to) {
    c.rcpts = curl_slist_append(c.rcpts, angleAddress(r).c_str());
  }
  curl_easy_setopt(c.h, CURLOPT_MAIL_RCPT, c.rcpts);
  curl_easy_setopt(c.h, CURLOPT_READFUNCTION, readPayload);
  curl_easy_setopt(c.h, CURLOPT_READDATA, &payload);
  curl_easy_setopt(c.h, CURLOPT_UPLOAD, 1L);
  const CURLcode rc = curl_easy_perform(c.h);
  if (CURLE_OK != rc) {
    const bool retry = (CURLE_LOGIN_DENIED != rc);
    throw ChannelError(std::string("e-mail: ") + (*err ? err : curl_easy_strerror(rc)), retry);
  }
}

} // namespace vscpalarm
