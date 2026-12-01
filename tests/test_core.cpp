// test_core.cpp
//
// vscpl2drv-alarm without the network: configuration, message templates and
// the rule engine (with simulated time).
//

#include "testutil.h"

#include "config.h"
#include "engine.h"
#include "event.h"
#include "text.h"

#include <fstream>
#include <regex>
#include <sstream>

#include "channels/channel.h"

using namespace vscpalarm;
using testutil::check;

namespace {

const char* G1 = "FF:FF:FF:FF:FF:FF:FF:FF:00:00:00:00:00:00:00:01";

std::string
wall(void)
{
  return "2026-12-01 12:00:00";
}

EventInfo
temp(double value, uint8_t guidLsb = 1, uint8_t index = 0)
{
  testutil::TestEvent e(10, 6, testutil::measurementFloat(static_cast<float>(value), 1, index), guidLsb);
  return eventInfo(e.get());
}

EventInfo
plain(uint16_t cls, uint16_t type, uint8_t guidLsb = 1)
{
  testutil::TestEvent e(cls, type, { 0, 3, 4 }, guidLsb);
  return eventInfo(e.get());
}

DriverConfig
config(const std::string& rules, const std::string& extra = "")
{
  return parseConfig(R"j({ "channels": { "c": { "type": "webhook", "url": "http://localhost/x" } }, )j" + extra +
                     R"j( "rules": [ )j" + rules + " ] }");
}

void
testTemplates()
{
  Vars v = { { "name", "Freezer" }, { "value", "-12.5" }, { "message", "a b&c\"\n" } };
  check(render("{{name}}: {{value}} {{ unknown }}!", v) == "Freezer: -12.5 !", "Placeholders, unknown gives empty");
  check(render("m={{message|url}}", v) == "m=a%20b%26c%22%0A", "|url");
  check(render("{\"m\":\"{{message|json}}\"}", v) == "{\"m\":\"a b&c\\\"\\n\"}", "|json");
  check(render("{{name", v) == "{{name", "An open {{ is kept");
  check(formatNumber(21.5) == "21.5" && formatNumber(0.1) == "0.1" && formatNumber(-30) == "-30", "Numbers");
  std::string err;
  try {
    checkTemplate("{{name}} {{valeu}}");
  }
  catch (const std::invalid_argument& e) {
    err = e.what();
  }
  check(err.find("{{valeu}}") != std::string::npos, "A misspelled placeholder is found: " + err);
  err.clear();
  try {
    checkTemplate("{{name|upper}}");
  }
  catch (const std::invalid_argument& e) {
    err = e.what();
  }
  check(err.find("|upper") != std::string::npos, "An unknown filter is found");
}

void
testConfig()
{
  DriverConfig c = parseConfig(R"j({
    // Comments are allowed
    "nodes": { "FF:FF:FF:FF:FF:FF:FF:FF:00:00:00:00:00:00:00:01": "Freezer" },
    "channels": {
      "mail": { "type": "email", "url": "smtp://mail:587", "from": "a@b", "to": ["c@d"] },
      "off":  { "type": "telegram", "enable": false }
    },
    "defaults": { "notify": ["mail"], "repeat": 600, "event": true },
    "rules": [
      { "name": "Too warm", "match": { "events": ["VSCP_CLASS1_MEASUREMENT:VSCP_TYPE_MEASUREMENT_TEMPERATURE"],
                                       "guids": ["FF:FF:FF:FF:FF:FF:FF:FF:00:00:00:00:00:00:00:*"], "sensorindex": 0 },
        "condition": { "type": "measurement", "max": -15, "for": 120, "hysteresis": 1 }, "per": "guid" },
      { "name": "Off", "enable": false, "condition": { "type": "missing", "within": 60 } },
      { "name": "Chatty", "notify": ["off"], "condition": { "type": "count", "count": 5, "within": 60 },
        "event": { "class": "VSCP_CLASS1_ALARM", "type": "VSCP_TYPE_ALARM_WARNING", "clear-type": false } }
    ] })j");
  check(c.rules.size() == 2, "Disabled rules are left out");
  check(c.channels.size() == 1 && c.channels.count("mail"), "Disabled channels are left out");
  const Rule& r = c.rules[0];
  check(r.match.events.size() == 1 && r.match.events[0].vscpClass == 10 && r.match.events[0].vscpType == 6,
        "Tokens in match.events");
  check(r.condition.max && *r.condition.max == -15 && !r.condition.min && r.condition.forSeconds == 120, "Condition");
  check(r.per == Per::Guid && r.notify == std::vector<std::string>{ "mail" } && r.repeat == 600 && r.event.enable,
        "Defaults are used");
  check(c.rules[1].event.type == 1 && !c.rules[1].event.sendClear && c.rules[1].notify[0] == "off",
        "Alarm event settings");
  check(c.nodes.at(G1) == "Freezer", "Node names");

  // A secret from a file, relative to the configuration file
  testutil::TempDir dir("vscpalarm-cfg");
  std::ofstream(dir.path("token")) << "123:ABC\nsecond line\n";
  std::ofstream(dir.path("alarm.json"))
    << R"j({ "channels": { "tg": { "type": "telegram", "token-file": "token", "chat-id": 42 } },
             "rules": [ { "name": "r", "notify": "tg", "condition": { "type": "missing", "within": 60 } } ] })j";
  c = loadConfig(dir.path("alarm.json"));
  check(c.channels.at("tg").settings["token"] == "123:ABC", "token-file: the first line of the file");

  struct Bad {
    const char* json;
    const char* expect;
  } bad[] = {
    { "{}", "rules" },
    { R"j({ "rules": [ { "condition": { "type": "measurement" } } ] })j", "min, max or both" },
    { R"j({ "rules": [ { "condition": { "type": "measurement", "min": 5, "max": 1 } } ] })j", "less than max" },
    { R"j({ "rules": [ { "condition": { "type": "count", "count": 2 } } ] })j", "within" },
    { R"j({ "rules": [ { "condition": { "type": "often" } } ] })j", "condition.type" },
    { R"j({ "rules": [ { "notify": ["nope"], "condition": { "type": "missing", "within": 5 } } ] })j",
      "no channel named 'nope'" },
    { R"j({ "rules": [ { "match": { "events": ["VSCP_CLASS1_MEASURMENT"] },
                         "condition": { "type": "missing", "within": 5 } } ] })j",
      "not a class token" },
    { R"j({ "rules": [ { "match": { "guids": ["FF:FF"] }, "condition": { "type": "missing", "within": 5 } } ] })j",
      "fewer than 16" },
    { R"j({ "rules": [ { "name": "a", "condition": { "type": "missing", "within": 5 } },
                       { "name": "a", "condition": { "type": "missing", "within": 5 } } ] })j",
      "Two rules are named" },
    { R"j({ "channels": { "x": { "type": "pigeon" } }, "rules": [] })j", "type must be one of" },
    { R"j({ "rules": [ { "per": "node", "condition": { "type": "missing", "within": 5 } } ] })j", "per must be" },
    { R"j({ "rules": [ { "event": { "type": "VSCP_TYPE_NOPE" }, "condition": { "type": "missing", "within": 5 } } ] })j",
      "not a type token" },
    { "{ not json", "not valid JSON" },
  };
  for (const auto& b : bad) {
    std::string msg;
    try {
      parseConfig(b.json);
    }
    catch (const std::exception& e) {
      msg = e.what();
    }
    check(msg.find(b.expect) != std::string::npos,
          std::string("Bad config gives a clear error (") + b.expect + "): '" + msg + "'");
  }
}

void
testEvents()
{
  EventInfo e = temp(-12.25, 1, 2);
  check(e.measurement && testutil::approx(e.value, -12.25) && e.unit == 1 && e.sensorIndex == 2,
        "Measurement decoded");
  check(e.guidText == G1, "GUID as text");
  testutil::TestEvent f(1060, 6, testutil::measurementDouble(45.5, 3, 7, 8, 1), 2);
  e = eventInfo(f.get());
  check(e.measurement && testutil::approx(e.value, 45.5) && e.zone == 7 && e.subzone == 8 && e.sensorIndex == 3,
        "CLASS2.MEASUREMENT_FLOAT with zone and subzone");
  e = plain(1, 2); // CLASS1.ALARM
  check(!e.measurement && e.zone == 3 && e.subzone == 4, "Zone and subzone of an alarm event");
}

void
testMeasurement()
{
  DriverConfig cfg = config(R"j({ "name": "Freezer", "notify": ["c"], "event": true,
    "match": { "events": ["10:6"] },
    "condition": { "type": "measurement", "min": -30, "max": -15, "for": 60, "hysteresis": 2 } })j");
  Engine eng(cfg, wall);
  check(eng.event(temp(-20), 0).empty(), "Within the limits: nothing");
  check(eng.event(temp(-10), 10).empty(), "Too warm: pending, nothing yet");
  check(eng.tick(69).empty(), "Not yet 60 s");
  auto a = eng.tick(70);
  check(a.size() == 1 && a[0].kind == ActionKind::Alarm, "Too warm for 60 s: alarm");
  check(!a.empty() && a[0].vars.at("value") == "-10" && a[0].vars.at("max") == "-15" && a[0].vars.at("state") == "ALARM",
        "Message values");
  check(!a.empty() && a[0].eventData == std::vector<uint8_t>({ 0, 0, 0 }), "Alarm event data");
  check(eng.event(temp(-14), 80).empty(), "Still too warm: no second alarm");
  check(eng.event(temp(-16), 90).empty(), "Within the limits, but not by the hysteresis: still active");
  a = eng.event(temp(-17.5), 100);
  check(a.size() == 1 && a[0].kind == ActionKind::Cleared && a[0].vars.at("duration") == "90",
        "Back by the hysteresis: cleared (out of the limits for 90 s)");

  // Out and back before 'for' passes: no alarm
  eng.event(temp(-40), 200);
  check(eng.event(temp(-20), 230).empty() && eng.tick(300).empty(), "Out for less than 'for': no alarm");

  // Non-measurements and other types are not looked at
  check(eng.event(plain(10, 6), 400).empty() && eng.event(temp(50), 401).size() == 0, "for 60 s, nothing yet");
  check(eng.tick(461).size() == 1, "...then the alarm");
}

void
testPerKeys()
{
  DriverConfig cfg = config(R"j({ "name": "Hot", "per": "sensor",
    "condition": { "type": "measurement", "max": 30 } })j");
  Engine eng(cfg, wall);
  auto a = eng.event(temp(40, 1, 0), 0);
  auto b = eng.event(temp(40, 1, 1), 0);
  auto c = eng.event(temp(40, 2, 0), 0);
  auto d = eng.event(temp(41, 1, 0), 1);
  check(a.size() == 1 && b.size() == 1 && c.size() == 1 && d.empty(), "One alarm per node and sensor, 'for' 0");
  check(!a.empty() && a[0].key == std::string(G1) + "/0" && !b.empty() && b[0].key == std::string(G1) + "/1",
        "Keys");
  check(eng.activeAlarms() == 3, "Three active");
}

void
testCount()
{
  DriverConfig cfg = config(R"j({ "name": "Chatty", "match": { "events": ["VSCP_CLASS1_ALARM:*"] },
    "condition": { "type": "count", "count": 3, "within": 10 } })j");
  Engine eng(cfg, wall);
  size_t alarms = 0;
  for (int i = 0; i < 3; i++) {
    alarms += eng.event(plain(1, 2), i).size();
  }
  check(alarms == 0, "3 within 10 s: not more than 3");
  auto a = eng.event(plain(1, 2), 3);
  check(a.size() == 1 && a[0].kind == ActionKind::Alarm && a[0].vars.at("count") == "4", "The 4th: alarm");
  check(eng.event(plain(1, 2), 4).empty(), "Already active");
  check(eng.event(plain(20, 1), 5).empty(), "Other classes do not count");
  check(eng.tick(10).empty(), "4 events in the window at 10 s (1, 2, 3, 4): still active");
  auto c = eng.tick(11);
  check(c.size() == 1 && c[0].kind == ActionKind::Cleared, "3 in the window at 11 s: cleared");
}

void
testMissing()
{
  DriverConfig cfg = config(R"j({ "name": "Heartbeat", "per": "guid",
    "match": { "events": ["VSCP_CLASS1_INFORMATION:VSCP_TYPE_INFORMATION_NODE_HEARTBEAT"],
               "guids": ["FF:FF:FF:FF:FF:FF:FF:FF:00:00:00:00:00:00:00:01", "FF:FF:FF:FF:FF:FF:FF:FF:00:00:00:00:00:00:00:*"] },
    "condition": { "type": "missing", "within": 60 } })j",
                            R"j("nodes": { "FF:FF:FF:FF:FF:FF:FF:FF:00:00:00:00:00:00:00:01": "Pump" },)j");
  Engine eng(cfg, wall);
  eng.tick(0);
  eng.event(plain(20, 9, 2), 10); // Node 02 is seen
  auto a = eng.tick(60);
  check(a.size() == 1 && a[0].key == G1 && a[0].vars.at("node") == "Pump",
        "A node named in match.guids that never sends: alarm after 60 s");
  check(eng.tick(69).empty(), "Node 02: not yet");
  a = eng.tick(70);
  check(a.size() == 1 && a[0].vars.at("seconds") == "60", "Node 02: 60 s after its last heartbeat");
  a = eng.event(plain(20, 9, 2), 75);
  check(a.size() == 1 && a[0].kind == ActionKind::Cleared, "It is back: cleared");
  check(eng.activeAlarms() == 1, "Node 01 still active");
}

void
testRepeatAndRateLimit()
{
  DriverConfig cfg = config(R"j({ "name": "Door", "repeat": 100,
    "match": { "events": ["VSCP_CLASS1_ALARM:*"] },
    "condition": { "type": "count", "count": 0, "within": 500 } })j");
  Engine eng(cfg, wall);
  auto a = eng.event(plain(1, 2), 0);
  check(a.size() == 1 && a[0].notify, "First alarm is notified");
  check(eng.tick(40).empty(), "No reminder before 100 s");
  auto r = eng.tick(100);
  check(r.size() == 1 && r[0].kind == ActionKind::Reminder && r[0].vars.at("state") == "STILL ACTIVE",
        "Reminder after 'repeat' seconds");
  check(eng.tick(150).empty() && (eng.tick(200).size() == 1), "And every 100 s");

  cfg = config(R"j({ "name": "Hot", "min-interval": 1000, "condition": { "type": "measurement", "max": 30 } })j");
  Engine eng2(cfg, wall);
  a = eng2.event(temp(40), 0);
  check(a.size() == 1 && a[0].notify, "Alarm, notified");
  check(eng2.event(temp(20), 10).size() == 1, "Cleared");
  a = eng2.event(temp(40), 20);
  check(a.size() == 1 && !a[0].notify, "Again within min-interval: not notified");
  eng2.event(temp(20), 30);
  a = eng2.event(temp(40), 1001);
  check(a.size() == 1 && a[0].notify, "After min-interval: notified again");
}

void
testSample(const char* path)
{
  // The shipped sample, with the secret files replaced by values
  std::ifstream f(path);
  std::stringstream ss;
  ss << f.rdbuf();
  const std::string text = std::regex_replace(ss.str(), std::regex("\"([a-z-]+)-file\": \"[^\"]*\""), "\"$1\": \"1234\"");
  std::string err;
  try {
    DriverConfig c = parseConfig(text);
    check(c.rules.size() == 3 && c.channels.size() == 2, "The sample configuration: 3 rules, 2 enabled channels");
    for (const auto& [name, ch] : c.channels) {
      makeChannel(ch);
    }
  }
  catch (const std::exception& e) {
    err = e.what();
  }
  check(err.empty(), "The sample configuration is valid: " + err);
}

} // namespace

int
main(int argc, char** argv)
{
  testTemplates();
  testConfig();
  testEvents();
  testMeasurement();
  testPerKeys();
  testCount();
  testMissing();
  testRepeatAndRateLimit();
  if (argc > 1) {
    testSample(argv[1]);
  }
  return testutil::result("core");
}
