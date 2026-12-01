// channels.cpp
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
// The notification channels that work over HTTP or SMTP, and the factory.
// The GSM modem channel is in modem.cpp.
//

#include "channel.h"
#include "http.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>

using json = nlohmann::json;

namespace vscpalarm {

std::unique_ptr<Channel>
makeModemChannel(const ChannelConfig& cfg); // modem.cpp

std::string
setting(const ChannelConfig& cfg, const char* key, const std::string& def, bool required)
{
  const json& s = cfg.settings;
  if (s.contains(key) && !s[key].is_null()) {
    if (s[key].is_string()) {
      return s[key].get<std::string>();
    }
    if (s[key].is_number() || s[key].is_boolean()) {
      return s[key].dump();
    }
    throw std::runtime_error("channels." + cfg.name + "." + key + " must be a string");
  }
  if (required) {
    throw std::runtime_error("channels." + cfg.name + ": " + key + " is not set");
  }
  return def;
}

std::vector<std::string>
recipients(const ChannelConfig& cfg, const char* key)
{
  std::vector<std::string> out;
  const json& s = cfg.settings;
  if (!s.contains(key) || s[key].is_null()) {
    throw std::runtime_error("channels." + cfg.name + ": " + key + " is not set");
  }
  auto add = [&](const json& v) {
    if (v.is_string()) {
      out.push_back(v.get<std::string>());
    }
    else if (v.is_number_integer()) {
      out.push_back(v.dump()); // Telegram chat ids are numbers
    }
    else {
      throw std::runtime_error("channels." + cfg.name + "." + key + " must be strings");
    }
  };
  if (s[key].is_array()) {
    for (const auto& v : s[key]) {
      add(v);
    }
  }
  else {
    add(s[key]);
  }
  if (out.empty()) {
    throw std::runtime_error("channels." + cfg.name + "." + key + " is empty");
  }
  return out;
}

long
numberSetting(const ChannelConfig& cfg, const char* key, long def)
{
  const json& s = cfg.settings;
  if (s.contains(key) && !s[key].is_null()) {
    if (!s[key].is_number_integer()) {
      throw std::runtime_error("channels." + cfg.name + "." + key + " must be a whole number");
    }
    return s[key].get<long>();
  }
  return def;
}

bool
boolSetting(const ChannelConfig& cfg, const char* key, bool def)
{
  const json& s = cfg.settings;
  if (s.contains(key) && !s[key].is_null()) {
    if (!s[key].is_boolean()) {
      throw std::runtime_error("channels." + cfg.name + "." + key + " must be true or false");
    }
    return s[key].get<bool>();
  }
  return def;
}

namespace {

/// Strip a trailing slash from a base URL
std::string
base(std::string url)
{
  while (!url.empty() && ('/' == url.back())) {
    url.pop_back();
  }
  return url;
}

/// Headers as an object {"Name": "value"} or a list ["Name: value"]
std::vector<std::string>
headerTemplates(const ChannelConfig& cfg)
{
  std::vector<std::string> out;
  const json& s = cfg.settings;
  if (!s.contains("headers") || s["headers"].is_null()) {
    return out;
  }
  if (s["headers"].is_object()) {
    for (auto it = s["headers"].begin(); it != s["headers"].end(); ++it) {
      if (!it.value().is_string()) {
        throw std::runtime_error("channels." + cfg.name + ".headers values must be strings");
      }
      out.push_back(it.key() + ": " + it.value().get<std::string>());
    }
  }
  else if (s["headers"].is_array()) {
    for (const auto& h : s["headers"]) {
      if (!h.is_string()) {
        throw std::runtime_error("channels." + cfg.name + ".headers must be strings");
      }
      out.push_back(h.get<std::string>());
    }
  }
  else {
    throw std::runtime_error("channels." + cfg.name + ".headers must be an object or a list");
  }
  return out;
}

class EmailChannel : public Channel {
public:
  explicit EmailChannel(const ChannelConfig& cfg)
    : Channel(cfg)
  {
    m_req.url = setting(cfg, "url");
    if (m_req.url.empty()) {
      // host and port instead of url
      const std::string host = setting(cfg, "host", "", true);
      const long port        = numberSetting(cfg, "port", 587);
      m_req.url              = ((465 == port) ? "smtps://" : "smtp://") + host + ":" + std::to_string(port);
    }
    if ((0 != m_req.url.rfind("smtp://", 0)) && (0 != m_req.url.rfind("smtps://", 0))) {
      throw std::runtime_error("channels." + cfg.name + ".url must start with smtp:// or smtps://");
    }
    m_req.user      = setting(cfg, "user");
    m_req.password  = setting(cfg, "password");
    m_req.from      = setting(cfg, "from", "", true);
    m_req.to        = recipients(cfg, "to");
    m_req.startTls  = boolSetting(cfg, "starttls", true);
    m_req.tlsVerify = boolSetting(cfg, "tls-verify", true);
    m_req.timeout   = numberSetting(cfg, "timeout", 30);
  }
  void send(const Message& msg) override
  {
    MailRequest req = m_req;
    req.subject     = msg.subject;
    req.text        = msg.text;
    mailSend(req);
  }

private:
  MailRequest m_req;
};

class TelegramChannel : public Channel {
public:
  explicit TelegramChannel(const ChannelConfig& cfg)
    : Channel(cfg)
  {
    m_token   = setting(cfg, "token", "", true);
    m_chats   = recipients(cfg, "chat-id");
    m_api     = base(setting(cfg, "api-url", "https://api.telegram.org"));
    m_timeout = numberSetting(cfg, "timeout", 30);
  }
  void send(const Message& msg) override
  {
    for (const auto& chat : m_chats) {
      HttpRequest req;
      req.url     = m_api + "/bot" + m_token + "/sendMessage";
      req.headers = { "Content-Type: application/json" };
      json body   = { { "text", msg.text }, { "disable_web_page_preview", true } };
      // A numeric chat id is sent as a number, a @channelname as text
      body["chat_id"] = (!chat.empty() && (std::isdigit(static_cast<unsigned char>(chat[0])) || ('-' == chat[0])))
                          ? json(std::stoll(chat))
                          : json(chat);
      req.body    = body.dump();
      req.timeout = m_timeout;
      const HttpResponse resp = httpSendOk(req, "Telegram (chat " + chat + ")");
      const json r            = json::parse(resp.body, nullptr, false);
      if (r.is_discarded() || !r.value("ok", false)) {
        throw ChannelError("Telegram (chat " + chat + "): " + resp.body.substr(0, 300), false);
      }
    }
  }

private:
  std::string m_token;
  std::vector<std::string> m_chats;
  std::string m_api;
  long m_timeout = 30;
};

class SignalChannel : public Channel {
public:
  explicit SignalChannel(const ChannelConfig& cfg)
    : Channel(cfg)
  {
    m_url        = base(setting(cfg, "url", "", true));
    m_number     = setting(cfg, "number", "", true);
    m_recipients = recipients(cfg, "recipients");
    m_user       = setting(cfg, "user");
    m_password   = setting(cfg, "password");
    m_timeout    = numberSetting(cfg, "timeout", 30);
  }
  void send(const Message& msg) override
  {
    HttpRequest req;
    req.url      = m_url + "/v2/send";
    req.headers  = { "Content-Type: application/json" };
    req.body     = json{ { "message", msg.text }, { "number", m_number }, { "recipients", m_recipients } }.dump();
    req.user     = m_user;
    req.password = m_password;
    req.timeout  = m_timeout;
    httpSendOk(req, "Signal");
  }

private:
  std::string m_url, m_number, m_user, m_password;
  std::vector<std::string> m_recipients;
  long m_timeout = 30;
};

class TwilioChannel : public Channel {
public:
  explicit TwilioChannel(const ChannelConfig& cfg)
    : Channel(cfg)
  {
    m_sid     = setting(cfg, "account-sid", "", true);
    m_token   = setting(cfg, "auth-token", "", true);
    m_from    = setting(cfg, "from");
    m_service = setting(cfg, "messaging-service-sid");
    if (m_from.empty() && m_service.empty()) {
      throw std::runtime_error("channels." + cfg.name + ": from or messaging-service-sid is not set");
    }
    m_to      = recipients(cfg, "to");
    m_api     = base(setting(cfg, "api-url", "https://api.twilio.com"));
    m_timeout = numberSetting(cfg, "timeout", 30);
  }
  void send(const Message& msg) override
  {
    for (const auto& to : m_to) {
      HttpRequest req;
      req.url      = m_api + "/2010-04-01/Accounts/" + urlEncode(m_sid) + "/Messages.json";
      req.headers  = { "Content-Type: application/x-www-form-urlencoded" };
      req.body     = "To=" + urlEncode(to) + "&Body=" + urlEncode(msg.text) +
                 (m_service.empty() ? "&From=" + urlEncode(m_from) : "&MessagingServiceSid=" + urlEncode(m_service));
      req.user     = m_sid;
      req.password = m_token;
      req.timeout  = m_timeout;
      httpSendOk(req, "Twilio SMS to " + to);
    }
  }

private:
  std::string m_sid, m_token, m_from, m_service, m_api;
  std::vector<std::string> m_to;
  long m_timeout = 30;
};

class ElksChannel : public Channel {
public:
  explicit ElksChannel(const ChannelConfig& cfg)
    : Channel(cfg)
  {
    m_user     = setting(cfg, "username", "", true);
    m_password = setting(cfg, "password", "", true);
    m_from     = setting(cfg, "from", "", true);
    m_to       = recipients(cfg, "to");
    m_api      = base(setting(cfg, "api-url", "https://api.46elks.com"));
    m_timeout  = numberSetting(cfg, "timeout", 30);
  }
  void send(const Message& msg) override
  {
    for (const auto& to : m_to) {
      HttpRequest req;
      req.url      = m_api + "/a1/sms";
      req.headers  = { "Content-Type: application/x-www-form-urlencoded" };
      req.body     = "from=" + urlEncode(m_from) + "&to=" + urlEncode(to) + "&message=" + urlEncode(msg.text);
      req.user     = m_user;
      req.password = m_password;
      req.timeout  = m_timeout;
      httpSendOk(req, "46elks SMS to " + to);
    }
  }

private:
  std::string m_user, m_password, m_from, m_api;
  std::vector<std::string> m_to;
  long m_timeout = 30;
};

/// sms-http (once per recipient, {{to}}) and webhook (once)
class HttpTemplateChannel : public Channel {
public:
  HttpTemplateChannel(const ChannelConfig& cfg, bool perRecipient)
    : Channel(cfg)
    , m_perRecipient(perRecipient)
  {
    m_url       = setting(cfg, "url", "", true);
    m_method    = setting(cfg, "method", "POST");
    m_headers   = headerTemplates(cfg);
    m_body      = setting(cfg, "body", perRecipient ? "" : "");
    m_user      = setting(cfg, "user");
    m_password  = setting(cfg, "password");
    m_timeout   = numberSetting(cfg, "timeout", 30);
    m_tlsVerify = boolSetting(cfg, "tls-verify", true);
    std::transform(m_method.begin(), m_method.end(), m_method.begin(),
                   [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    if (perRecipient) {
      m_to = recipients(cfg, "to");
      if (m_body.empty() && ("GET" != m_method)) {
        throw std::runtime_error("channels." + cfg.name + ": body is not set");
      }
    }
    const std::string contentType = setting(cfg, "content-type", perRecipient ? "application/x-www-form-urlencoded"
                                                                               : "application/json");
    bool haveType = false;
    for (const auto& h : m_headers) {
      haveType = haveType || (0 == h.rfind("Content-Type:", 0)) || (0 == h.rfind("content-type:", 0));
    }
    if (!haveType && ("GET" != m_method)) {
      m_headers.push_back("Content-Type: " + contentType);
    }
    // The templates are checked now, not when the first alarm comes
    try {
      checkTemplate(m_url);
      checkTemplate(m_body);
      for (const auto& h : m_headers) {
        checkTemplate(h);
      }
    }
    catch (const std::invalid_argument& e) {
      throw std::runtime_error("channels." + cfg.name + ": " + e.what());
    }
  }
  void send(const Message& msg) override
  {
    Vars vars       = msg.vars;
    vars["message"] = msg.text;
    vars["subject"] = msg.subject;
    const std::vector<std::string> targets = m_perRecipient ? m_to : std::vector<std::string>{ "" };
    for (const auto& to : targets) {
      vars["to"] = to;
      HttpRequest req;
      req.method = m_method;
      req.url    = render(m_url, vars);
      for (const auto& h : m_headers) {
        req.headers.push_back(render(h, vars));
      }
      if (m_body.empty() && !m_perRecipient) {
        // Default webhook body: every value as JSON
        json body = json::object();
        for (const auto& [k, v] : vars) {
          if (!k.empty() && ("to" != k)) {
            body[k] = v;
          }
        }
        req.body = body.dump();
      }
      else {
        req.body = render(m_body, vars);
      }
      req.user      = m_user;
      req.password  = m_password;
      req.timeout   = m_timeout;
      req.tlsVerify = m_tlsVerify;
      httpSendOk(req, m_perRecipient ? "SMS gateway (to " + to + ")" : "webhook");
    }
  }

private:
  bool m_perRecipient;
  std::string m_url, m_method, m_body, m_user, m_password;
  std::vector<std::string> m_headers, m_to;
  long m_timeout   = 30;
  bool m_tlsVerify = true;
};

} // namespace

std::unique_ptr<Channel>
makeChannel(const ChannelConfig& cfg)
{
  if ("email" == cfg.type) {
    return std::make_unique<EmailChannel>(cfg);
  }
  if ("telegram" == cfg.type) {
    return std::make_unique<TelegramChannel>(cfg);
  }
  if ("signal" == cfg.type) {
    return std::make_unique<SignalChannel>(cfg);
  }
  if ("sms-twilio" == cfg.type) {
    return std::make_unique<TwilioChannel>(cfg);
  }
  if ("sms-46elks" == cfg.type) {
    return std::make_unique<ElksChannel>(cfg);
  }
  if ("sms-http" == cfg.type) {
    return std::make_unique<HttpTemplateChannel>(cfg, true);
  }
  if ("webhook" == cfg.type) {
    return std::make_unique<HttpTemplateChannel>(cfg, false);
  }
  if ("sms-modem" == cfg.type) {
    return makeModemChannel(cfg);
  }
  throw std::runtime_error("channels." + cfg.name + ": unknown type " + cfg.type);
}

} // namespace vscpalarm
