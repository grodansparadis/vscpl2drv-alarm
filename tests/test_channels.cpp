// test_channels.cpp
//
// The notification channels against local mock servers: the requests that
// Telegram, Signal, Twilio, 46elks, an SMS gateway, a webhook and an SMTP
// server get, and the AT commands a GSM modem gets.
//

#include "testutil.h"

#include "mockservers.h"

#include "channels/channel.h"

#include <nlohmann/json.hpp>

#include <csignal>

using namespace vscpalarm;
using testutil::check;
using json = nlohmann::json;

namespace {

ChannelConfig
channel(const std::string& type, json settings)
{
  ChannelConfig c;
  c.name             = "test-" + type;
  c.type             = type;
  settings["type"]   = type;
  c.settings         = settings;
  return c;
}

Message
message(void)
{
  Message m;
  m.subject = "ALARM: Freezer";
  m.text    = "ALARM: Freezer - -10 °C & rising";
  m.vars    = { { "name", "Freezer" }, { "value", "-10" }, { "state", "ALARM" } };
  return m;
}

/// "user:password" from a Basic Authorization header
std::string
basicAuth(const std::string& header)
{
  static const std::string b64 = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  const std::string in         = header.substr(header.find(' ') + 1);
  std::string out;
  int val = 0, bits = -8;
  for (const char c : in) {
    const size_t pos = b64.find(c);
    if (std::string::npos == pos) {
      break;
    }
    val = (val << 6) + static_cast<int>(pos);
    bits += 6;
    if (bits >= 0) {
      out += static_cast<char>((val >> bits) & 0xff);
      bits -= 8;
    }
  }
  return out;
}

std::string
errorOf(Channel& ch, const Message& m, bool* retry = nullptr)
{
  try {
    ch.send(m);
  }
  catch (const ChannelError& e) {
    if (retry) {
      *retry = e.retry();
    }
    return e.what();
  }
  return "";
}

void
testTelegram(mock::HttpServer& srv)
{
  srv.clear();
  auto ch = makeChannel(channel("telegram", { { "token", "123:ABC" }, { "chat-id", json::array({ 42, "@alarms" }) },
                                              { "api-url", srv.url() } }));
  ch->send(message());
  auto r = srv.requests();
  check(r.size() == 2, "Telegram: one request per chat");
  if (r.size() == 2) {
    const json b0 = json::parse(r[0].body), b1 = json::parse(r[1].body);
    check(r[0].method == "POST" && r[0].path == "/bot123:ABC/sendMessage", "Telegram: path " + r[0].path);
    check(b0["chat_id"] == 42 && b1["chat_id"] == "@alarms", "Telegram: numeric and @channel chat ids");
    check(b0["text"] == message().text, "Telegram: the text (UTF-8)");
  }
  srv.respond(200, "{\"ok\":false,\"description\":\"chat not found\"}");
  bool retry = true;
  const std::string err = errorOf(*ch, message(), &retry);
  check(err.find("chat not found") != std::string::npos && !retry, "Telegram: ok=false is an error, no retry");
  srv.respond(200, "{\"ok\":true}");
}

void
testSignal(mock::HttpServer& srv)
{
  srv.clear();
  srv.respond(201, "{\"timestamp\":\"1\"}");
  auto ch = makeChannel(channel("signal", { { "url", srv.url() + "/" }, { "number", "+46700000001" },
                                            { "recipients", json::array({ "+46700000002", "+46700000003" }) } }));
  ch->send(message());
  auto r = srv.requests();
  check(r.size() == 1 && r[0].path == "/v2/send", "Signal: one request to /v2/send");
  if (!r.empty()) {
    const json b = json::parse(r[0].body);
    check(b["number"] == "+46700000001" && b["recipients"].size() == 2 && b["message"] == message().text,
          "Signal: number, recipients and message");
  }
  srv.respond(200, "{\"ok\":true}");
}

void
testTwilioAndElks(mock::HttpServer& srv)
{
  srv.clear();
  srv.respond(201, "{\"sid\":\"SM1\"}");
  auto tw = makeChannel(channel("sms-twilio", { { "account-sid", "AC1" }, { "auth-token", "tok" },
                                                { "from", "+15550001" }, { "to", json::array({ "+46700000002" }) },
                                                { "api-url", srv.url() } }));
  tw->send(message());
  auto r = srv.requests();
  check(r.size() == 1 && r[0].path == "/2010-04-01/Accounts/AC1/Messages.json", "Twilio: path");
  if (!r.empty()) {
    check(basicAuth(r[0].headers["authorization"]) == "AC1:tok", "Twilio: basic auth with the SID and token");
    check(r[0].body.find("To=%2B46700000002") != std::string::npos && r[0].body.find("From=%2B15550001") != std::string::npos &&
            r[0].body.find("Body=ALARM%3A%20Freezer") != std::string::npos,
          "Twilio: form body " + r[0].body);
  }
  srv.clear();
  srv.respond(200, "{\"status\":\"created\"}");
  auto elks = makeChannel(channel("sms-46elks", { { "username", "u1" }, { "password", "p1" }, { "from", "Alarm" },
                                                  { "to", "+46700000002" }, { "api-url", srv.url() } }));
  elks->send(message());
  r = srv.requests();
  check(r.size() == 1 && r[0].path == "/a1/sms" && basicAuth(r[0].headers["authorization"]) == "u1:p1", "46elks: path and auth");
  if (!r.empty()) {
    check(r[0].body.find("from=Alarm&to=%2B46700000002&message=") == 0, "46elks: form body " + r[0].body);
  }
  // Errors: 401 is not retried, 503 is
  srv.respond(401, "bad credentials");
  bool retry = true;
  check(errorOf(*elks, message(), &retry).find("HTTP 401") != std::string::npos && !retry, "HTTP 401: no retry");
  srv.respond(503, "busy");
  retry = false;
  check(errorOf(*elks, message(), &retry).find("HTTP 503") != std::string::npos && retry, "HTTP 503: retry");
  srv.respond(200, "{\"ok\":true}");
}

void
testSmsHttpAndWebhook(mock::HttpServer& srv)
{
  srv.clear();
  auto gw = makeChannel(channel("sms-http", { { "url", srv.url() + "/send?key=K" },
                                              { "headers", { { "X-Name", "{{name}}" } } },
                                              { "body", "to={{to|url}}&text={{message|url}}" },
                                              { "to", json::array({ "+461", "+462" }) } }));
  gw->send(message());
  auto r = srv.requests();
  check(r.size() == 2 && r[0].path == "/send?key=K" && r[0].headers["x-name"] == "Freezer", "sms-http: URL and header");
  if (r.size() == 2) {
    check(r[1].body.find("to=%2B462&text=ALARM%3A") == 0, "sms-http: body per recipient " + r[1].body);
    check(r[0].headers["content-type"] == "application/x-www-form-urlencoded", "sms-http: form content type");
  }
  srv.clear();
  auto hook = makeChannel(channel("webhook", { { "url", srv.url() + "/hook/{{name|url}}" } }));
  hook->send(message());
  r = srv.requests();
  check(r.size() == 1 && r[0].path == "/hook/Freezer", "webhook: URL template");
  if (!r.empty()) {
    const json b = json::parse(r[0].body);
    check(b["message"] == message().text && b["value"] == "-10" && b["state"] == "ALARM", "webhook: default JSON body");
  }
  srv.clear();
  auto hook2 = makeChannel(channel("webhook", { { "url", srv.url() }, { "method", "put" },
                                                { "body", "{\"text\":\"{{message|json}}\"}" } }));
  hook2->send(message());
  r = srv.requests();
  check(r.size() == 1 && r[0].method == "PUT" && json::parse(r[0].body)["text"] == message().text,
        "webhook: method and body template");
  std::string err;
  try {
    makeChannel(channel("webhook", { { "url", srv.url() }, { "body", "{{nope}}" } }));
  }
  catch (const std::exception& e) {
    err = e.what();
  }
  check(err.find("{{nope}}") != std::string::npos, "webhook: an unknown placeholder is found at start");
}

void
testEmail()
{
  mock::SmtpServer smtp;
  auto ch = makeChannel(channel("email", { { "url", "smtp://127.0.0.1:" + std::to_string(smtp.port()) },
                                           { "starttls", false }, { "user", "alarm" }, { "password", "pw" },
                                           { "from", "VSCP alarm <alarm@example.com>" },
                                           { "to", json::array({ "a@example.com", "b@example.com" }) } }));
  const std::string err0 = errorOf(*ch, message());
  check(err0.empty(), "E-mail: sent (" + err0 + ")");
  auto m = smtp.mails();
  check(m.size() == 1, "E-mail: one message");
  if (!m.empty()) {
    check(m[0].from.find("<alarm@example.com>") != std::string::npos && m[0].to.size() == 2, "E-mail: envelope");
    check(m[0].data.find("Subject: ALARM: Freezer") != std::string::npos, "E-mail: subject");
    check(m[0].data.find("To: a@example.com, b@example.com") != std::string::npos, "E-mail: To header");
    check(m[0].data.find("charset=UTF-8") != std::string::npos &&
            m[0].data.find(message().text) != std::string::npos,
          "E-mail: UTF-8 text");
    check(!m[0].auth.empty(), "E-mail: logged in");
  }
  std::string err;
  try {
    makeChannel(channel("email", { { "url", "http://x" }, { "from", "a@b" }, { "to", "c@d" } }));
  }
  catch (const std::exception& e) {
    err = e.what();
  }
  check(err.find("smtp://") != std::string::npos, "E-mail: the URL must be smtp:// or smtps://");
}

void
testModem()
{
  {
    mock::FakeModem modem(true);
    auto ch = makeChannel(channel("sms-modem", { { "port", modem.port() }, { "pin", "1234" },
                                                 { "to", json::array({ "+46700000002", "+46700000003" }) } }));
    Message m = message();
    m.text    = "Frysen: -10 °C, dörr öppen " + std::string(200, 'x');
    ch->send(m);
    const auto cmds = modem.commands();
    auto has        = [&](const std::string& c) { return std::find(cmds.begin(), cmds.end(), c) != cmds.end(); };
    check(has("AT") && has("ATE0") && has("AT+CPIN=\"1234\"") && has("AT+CMGF=1"), "Modem: AT, PIN, text mode");
    const auto sms = modem.sms();
    check(sms.size() == 2 && sms[0].first == "+46700000002" && sms[1].first == "+46700000003", "Modem: one SMS per number");
    if (!sms.empty()) {
      check(sms[0].second.size() == 160, "Modem: cut to 160 characters");
      check(sms[0].second.rfind("Frysen: -10 degC, dorr oppen ", 0) == 0, "Modem: ASCII text: " + sms[0].second.substr(0, 40));
    }
  }
  {
    mock::FakeModem modem(false, true);
    auto ch = makeChannel(channel("sms-modem", { { "port", modem.port() }, { "to", "+46700000002" } }));
    check(errorOf(*ch, message()).find("+CMS ERROR") != std::string::npos, "Modem: a failed send is an error");
  }
  bool retry = true;
  auto ch    = makeChannel(channel("sms-modem", { { "port", "/dev/does-not-exist" }, { "to", "+4670" } }));
  check(errorOf(*ch, message(), &retry).find("can not open") != std::string::npos, "Modem: a missing port");
}

} // namespace

int
main()
{
  std::signal(SIGPIPE, SIG_IGN);
  {
    mock::HttpServer srv;
    testTelegram(srv);
    testSignal(srv);
    testTwilioAndElks(srv);
    testSmsHttpAndWebhook(srv);
  }
  testEmail();
  testModem();
  return testutil::result("channels");
}
