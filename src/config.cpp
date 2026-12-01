// config.cpp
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

#include "config.h"

#include "vscptokens.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>
#include <stdexcept>

using json   = nlohmann::json;
namespace fs = std::filesystem;

namespace vscpalarm {

int
lookupToken(const std::string& name, bool isClass)
{
  std::string up = name;
  std::transform(up.begin(), up.end(), up.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
  if (isClass) {
    for (const auto& t : vscptokens::class_tokens) {
      if (up == t.name) {
        return t.value;
      }
    }
  }
  else {
    for (const auto& t : vscptokens::type_tokens) {
      if (up == t.name) {
        return t.value;
      }
    }
  }
  return -1;
}

ClassType
parseClassType(const std::string& text)
{
  auto part = [&](const std::string& s, bool isClass) -> int {
    const auto first = s.find_first_not_of(" \t");
    const auto last  = s.find_last_not_of(" \t");
    if (std::string::npos == first) {
      throw std::invalid_argument("Empty class or type in '" + text + "'");
    }
    const std::string v = s.substr(first, last - first + 1);
    if ("*" == v) {
      return -1;
    }
    if (std::isalpha(static_cast<unsigned char>(v[0]))) {
      const int n = lookupToken(v, isClass);
      if (n < 0) {
        const bool other = (lookupToken(v, !isClass) >= 0);
        throw std::invalid_argument("'" + v + "' in '" + text + "' is not a " + (isClass ? "class" : "type") +
                                    " token" +
                                    (other ? std::string(" (it is a ") + (isClass ? "type" : "class") + " token)"
                                           : std::string(" of vscp-class.h/vscp-type.h")));
      }
      return n;
    }
    size_t used = 0;
    long n      = 0;
    try {
      n = std::stol(v, &used, 0);
    }
    catch (...) {
      used = 0;
    }
    if ((used != v.size()) || (n < 0) || (n > 0xffff)) {
      throw std::invalid_argument("'" + v + "' in '" + text + "' is not a class/type number, token or *");
    }
    return static_cast<int>(n);
  };
  ClassType ct;
  const auto colon = text.find(':');
  if (std::string::npos == colon) {
    ct.vscpClass = part(text, true);
  }
  else {
    ct.vscpClass = part(text.substr(0, colon), true);
    ct.vscpType  = part(text.substr(colon + 1), false);
  }
  return ct;
}

GuidPattern
parseGuidPattern(const std::string& text)
{
  GuidPattern p;
  std::string s;
  for (const char c : text) {
    if (!std::isspace(static_cast<unsigned char>(c))) {
      s += c;
    }
  }
  size_t pos = 0;
  for (int i = 0; i < 16; i++) {
    const size_t end    = s.find(':', pos);
    const std::string b = s.substr(pos, (std::string::npos == end) ? std::string::npos : end - pos);
    if (("*" == b) || ("**" == b)) {
      p.mask[i] = 0;
    }
    else {
      size_t used = 0;
      unsigned long n = 0;
      try {
        n = std::stoul(b, &used, 16);
      }
      catch (...) {
        used = 0;
      }
      if (b.empty() || (b.size() > 2) || (used != b.size()) || (n > 0xff)) {
        throw std::invalid_argument("'" + text + "' is not a GUID like FF:FF:FF:FF:FF:FF:FF:FE:00:00:00:00:00:00:00:*");
      }
      p.guid[i] = static_cast<uint8_t>(n);
      p.mask[i] = 0xff;
    }
    if (15 == i) {
      if (std::string::npos != end) {
        throw std::invalid_argument("'" + text + "' has more than 16 bytes");
      }
    }
    else if (std::string::npos == end) {
      throw std::invalid_argument("'" + text + "' has fewer than 16 bytes");
    }
    pos = end + 1;
  }
  return p;
}

bool
GuidPattern::exact(void) const
{
  for (int i = 0; i < 16; i++) {
    if (0xff != mask[i]) {
      return false;
    }
  }
  return true;
}

std::string
classToken(uint16_t vscpClass)
{
  for (const auto& t : vscptokens::class_tokens) {
    if (vscpClass == t.value) {
      return t.name;
    }
  }
  return "";
}

std::string
guidToString(const uint8_t* guid)
{
  static const char digits[] = "0123456789ABCDEF";
  std::string out(47, ':');
  for (size_t i = 0; i < 16; i++) {
    out[3 * i]     = digits[guid[i] >> 4];
    out[3 * i + 1] = digits[guid[i] & 0x0f];
  }
  return out;
}

namespace {

const std::set<std::string> kChannelTypes = { "email",     "telegram", "signal",    "sms-twilio",
                                              "sms-46elks", "sms-http", "sms-modem", "webhook" };

std::string
readTextFile(const std::string& path)
{
  std::ifstream f(path, std::ios::binary);
  if (!f) {
    throw std::runtime_error("Unable to read " + path);
  }
  std::stringstream ss;
  ss << f.rdbuf();
  return ss.str();
}

/// A path relative to the configuration file's folder
std::string
resolve(const std::string& file, const std::string& configPath)
{
  fs::path p(file);
  if (p.is_relative() && !configPath.empty()) {
    p = fs::path(configPath).parent_path() / p;
  }
  return p.string();
}

template<typename T>
void
getIf(const json& j, const char* key, T& out, const std::string& where = "")
{
  if (j.contains(key) && !j[key].is_null()) {
    try {
      out = j[key].get<T>();
    }
    catch (const json::exception&) {
      throw std::runtime_error(where + "'" + key + "' has the wrong type");
    }
  }
}

/// A class or type given as a number or a token ("VSCP_CLASS1_ALARM")
uint16_t
classOrType(const json& v, bool isClass, const std::string& what)
{
  if (v.is_number_unsigned() && (v.get<uint64_t>() <= 0xffff)) {
    return static_cast<uint16_t>(v.get<uint64_t>());
  }
  if (v.is_string()) {
    const std::string s = v.get<std::string>();
    if (!s.empty() && std::isalpha(static_cast<unsigned char>(s[0]))) {
      const int n = lookupToken(s, isClass);
      if (n < 0) {
        throw std::runtime_error(what + ": '" + s + "' is not a " + (isClass ? "class" : "type") + " token");
      }
      return static_cast<uint16_t>(n);
    }
    try {
      size_t used = 0;
      const unsigned long n = std::stoul(s, &used, 0);
      if ((used == s.size()) && (n <= 0xffff)) {
        return static_cast<uint16_t>(n);
      }
    }
    catch (...) {
    }
  }
  throw std::runtime_error(what + " must be a " + (isClass ? "class" : "type") + " number or token");
}

/// "something-file": the first line of the file is the value of "something"
void
readSecretFiles(json& settings, const std::string& path, const std::string& where)
{
  std::vector<std::string> keys;
  for (auto it = settings.begin(); it != settings.end(); ++it) {
    const std::string& k = it.key();
    if ((k.size() > 5) && (0 == k.compare(k.size() - 5, 5, "-file")) && it.value().is_string()) {
      keys.push_back(k);
    }
  }
  for (const auto& k : keys) {
    std::string text = readTextFile(resolve(settings[k].get<std::string>(), path));
    text             = text.substr(0, text.find_first_of("\r\n"));
    settings[k.substr(0, k.size() - 5)] = text;
    (void)where;
  }
}

/// A string or a list of strings
std::vector<std::string>
stringList(const json& v, const std::string& what)
{
  std::vector<std::string> out;
  if (v.is_string()) {
    out.push_back(v.get<std::string>());
  }
  else if (v.is_array()) {
    for (const auto& item : v) {
      if (!item.is_string()) {
        throw std::runtime_error(what + " must be a list of strings");
      }
      out.push_back(item.get<std::string>());
    }
  }
  else if (!v.is_null()) {
    throw std::runtime_error(what + " must be a string or a list of strings");
  }
  return out;
}

void
parseAlarmEvent(const json& e, AlarmEvent& ev, const std::string& where)
{
  if (e.is_boolean()) {
    ev.enable = e.get<bool>();
    return;
  }
  if (!e.is_object()) {
    throw std::runtime_error(where + "event must be true/false or an object");
  }
  ev.enable = true;
  getIf(e, "enable", ev.enable, where + "event: ");
  if (e.contains("class")) {
    ev.vscpClass  = classOrType(e["class"], true, where + "event.class");
    ev.clearClass = ev.vscpClass;
  }
  if (e.contains("type")) {
    ev.type = classOrType(e["type"], false, where + "event.type");
  }
  if (e.contains("clear-class")) {
    ev.clearClass = classOrType(e["clear-class"], true, where + "event.clear-class");
  }
  if (e.contains("clear-type")) {
    if (e["clear-type"].is_boolean() && !e["clear-type"].get<bool>()) {
      ev.sendClear = false;
    }
    else {
      ev.clearType = classOrType(e["clear-type"], false, where + "event.clear-type");
    }
  }
  getIf(e, "send-clear", ev.sendClear, where + "event: ");
  int index = ev.index;
  getIf(e, "index", index, where + "event: ");
  getIf(e, "zone", ev.zone, where + "event: ");
  getIf(e, "subzone", ev.subzone, where + "event: ");
  getIf(e, "priority", ev.priority, where + "event: ");
  if ((index < 0) || (index > 255) || (ev.zone < -1) || (ev.zone > 255) || (ev.subzone < -1) || (ev.subzone > 255)) {
    throw std::runtime_error(where + "event.index, zone and subzone must be 0 to 255");
  }
  if ((ev.priority < 0) || (ev.priority > 7)) {
    throw std::runtime_error(where + "event.priority must be 0 to 7");
  }
  ev.index = static_cast<uint8_t>(index);
  if (e.contains("data")) {
    if (!e["data"].is_array()) {
      throw std::runtime_error(where + "event.data must be a list of bytes");
    }
    for (const auto& b : e["data"]) {
      if (!b.is_number_unsigned() || (b.get<uint64_t>() > 255)) {
        throw std::runtime_error(where + "event.data must be bytes (0 to 255)");
      }
      ev.data.push_back(static_cast<uint8_t>(b.get<uint64_t>()));
    }
    if (ev.data.size() > 512) {
      throw std::runtime_error(where + "event.data has more than 512 bytes");
    }
  }
}

/// The settings a rule takes from "defaults" (when it does not set them itself)
void
parseRuleCommon(const json& r, Rule& rule, const std::string& where)
{
  if (r.contains("notify")) {
    rule.notify = stringList(r["notify"], where + "notify");
  }
  getIf(r, "message", rule.message, where);
  getIf(r, "clear-message", rule.clearMessage, where);
  getIf(r, "subject", rule.subject, where);
  getIf(r, "notify-clear", rule.notifyClear, where);
  getIf(r, "repeat", rule.repeat, where);
  getIf(r, "min-interval", rule.minInterval, where);
  if (r.contains("per")) {
    const std::string per = r["per"].is_string() ? r["per"].get<std::string>() : "";
    if ("rule" == per) {
      rule.per = Per::Rule;
    }
    else if ("guid" == per) {
      rule.per = Per::Guid;
    }
    else if ("sensor" == per) {
      rule.per = Per::Sensor;
    }
    else {
      throw std::runtime_error(where + "per must be \"rule\", \"guid\" or \"sensor\"");
    }
  }
  if (r.contains("event")) {
    parseAlarmEvent(r["event"], rule.event, where);
  }
}

std::optional<int>
optionalInt(const json& m, const char* key, int lo, int hi, const std::string& where)
{
  if (!m.contains(key) || m[key].is_null()) {
    return std::nullopt;
  }
  if (!m[key].is_number_integer() || (m[key].get<int64_t>() < lo) || (m[key].get<int64_t>() > hi)) {
    throw std::runtime_error(where + key + " must be " + std::to_string(lo) + " to " + std::to_string(hi));
  }
  return static_cast<int>(m[key].get<int64_t>());
}

Rule
parseRule(const json& r, const Rule& defaults, size_t n)
{
  Rule rule = defaults;
  getIf(r, "name", rule.name);
  if (rule.name.empty()) {
    rule.name = "rule " + std::to_string(n + 1);
  }
  const std::string where = "rules[" + std::to_string(n) + "] (" + rule.name + "): ";
  getIf(r, "enable", rule.enable, where);
  parseRuleCommon(r, rule, where);

  // match
  if (r.contains("match")) {
    const json& m = r["match"];
    if (!m.is_object()) {
      throw std::runtime_error(where + "match must be an object");
    }
    if (m.contains("events")) {
      for (const auto& s : stringList(m["events"], where + "match.events")) {
        try {
          rule.match.events.push_back(parseClassType(s));
        }
        catch (const std::invalid_argument& e) {
          throw std::runtime_error(where + "match.events: " + e.what());
        }
      }
    }
    if (m.contains("guids")) {
      for (const auto& s : stringList(m["guids"], where + "match.guids")) {
        try {
          rule.match.guids.push_back(parseGuidPattern(s));
        }
        catch (const std::invalid_argument& e) {
          throw std::runtime_error(where + "match.guids: " + e.what());
        }
      }
    }
    rule.match.sensorIndex = optionalInt(m, "sensorindex", 0, 255, where + "match.");
    rule.match.unit        = optionalInt(m, "unit", 0, 255, where + "match.");
    rule.match.zone        = optionalInt(m, "zone", 0, 255, where + "match.");
    rule.match.subzone     = optionalInt(m, "subzone", 0, 255, where + "match.");
  }

  // condition
  if (!r.contains("condition") || !r["condition"].is_object()) {
    throw std::runtime_error(where + "condition is missing");
  }
  const json& c = r["condition"];
  std::string type;
  getIf(c, "type", type, where + "condition: ");
  Condition& cond = rule.condition;
  if ("measurement" == type) {
    cond.type = ConditionType::Measurement;
    double v  = 0;
    if (c.contains("min")) {
      getIf(c, "min", v, where + "condition: ");
      cond.min = v;
    }
    if (c.contains("max")) {
      getIf(c, "max", v, where + "condition: ");
      cond.max = v;
    }
    getIf(c, "hysteresis", cond.hysteresis, where + "condition: ");
    getIf(c, "for", cond.forSeconds, where + "condition: ");
    if (!cond.min && !cond.max) {
      throw std::runtime_error(where + "a measurement condition needs min, max or both");
    }
    if (cond.min && cond.max && (*cond.min >= *cond.max)) {
      throw std::runtime_error(where + "condition.min must be less than max");
    }
    if (cond.hysteresis < 0) {
      throw std::runtime_error(where + "condition.hysteresis can not be negative");
    }
  }
  else if ("count" == type) {
    cond.type = ConditionType::Count;
    getIf(c, "count", cond.count, where + "condition: ");
    getIf(c, "within", cond.within, where + "condition: ");
    if (cond.within < 1) {
      throw std::runtime_error(where + "a count condition needs within (seconds, at least 1)");
    }
  }
  else if ("missing" == type) {
    cond.type = ConditionType::Missing;
    getIf(c, "within", cond.within, where + "condition: ");
    if (cond.within < 1) {
      throw std::runtime_error(where + "a missing condition needs within (seconds, at least 1)");
    }
  }
  else {
    throw std::runtime_error(where + "condition.type must be \"measurement\", \"count\" or \"missing\"");
  }
  if ((ConditionType::Measurement != cond.type) && (Per::Sensor == rule.per) && !rule.match.sensorIndex) {
    // Allowed: sensor is only known for measurements, others use 0
  }
  return rule;
}

} // namespace

DriverConfig
parseConfig(const std::string& jsonText, const std::string& path)
{
  json j;
  try {
    j = json::parse(jsonText, nullptr, true, true); // Comments allowed
  }
  catch (const json::parse_error& e) {
    throw std::runtime_error(std::string("Configuration is not valid JSON: ") + e.what());
  }
  if (!j.is_object()) {
    throw std::runtime_error("Configuration must be a JSON object");
  }

  DriverConfig cfg;
  getIf(j, "debug", cfg.debug);

  if (j.contains("logging") && j["logging"].is_object()) {
    const json& l = j["logging"];
    getIf(l, "console-enable-log", cfg.logging.consoleEnable);
    getIf(l, "console-log-level", cfg.logging.consoleLevel);
    getIf(l, "console-pattern", cfg.logging.consolePattern);
    getIf(l, "file-enable-log", cfg.logging.fileEnable);
    getIf(l, "file-log-level", cfg.logging.fileLevel);
    getIf(l, "file-pattern", cfg.logging.filePattern);
    getIf(l, "file-path", cfg.logging.filePath);
    getIf(l, "file-max-size", cfg.logging.fileMaxSize);
    getIf(l, "file-max-files", cfg.logging.fileMaxFiles);
  }

  // Names of nodes for the messages
  if (j.contains("nodes")) {
    if (!j["nodes"].is_object()) {
      throw std::runtime_error("nodes must be an object, GUID: name");
    }
    for (auto it = j["nodes"].begin(); it != j["nodes"].end(); ++it) {
      GuidPattern g;
      try {
        g = parseGuidPattern(it.key());
      }
      catch (const std::invalid_argument& e) {
        throw std::runtime_error(std::string("nodes: ") + e.what());
      }
      if (!g.exact() || !it.value().is_string()) {
        throw std::runtime_error("nodes: '" + it.key() + "' must be a full GUID with a name");
      }
      cfg.nodes[guidToString(g.guid)] = it.value().get<std::string>();
    }
  }

  // Notification channels
  if (j.contains("channels")) {
    if (!j["channels"].is_object()) {
      throw std::runtime_error("channels must be an object, name: settings");
    }
    for (auto it = j["channels"].begin(); it != j["channels"].end(); ++it) {
      const std::string where = "channels." + it.key() + ": ";
      if (!it.value().is_object()) {
        throw std::runtime_error(where + "must be an object");
      }
      ChannelConfig ch;
      ch.name     = it.key();
      ch.settings = it.value();
      getIf(ch.settings, "type", ch.type, where);
      if (!kChannelTypes.count(ch.type)) {
        std::string types;
        for (const auto& t : kChannelTypes) {
          types += (types.empty() ? "" : ", ") + t;
        }
        throw std::runtime_error(where + "type must be one of " + types);
      }
      bool enable = true;
      getIf(ch.settings, "enable", enable, where);
      if (!enable) {
        continue;
      }
      readSecretFiles(ch.settings, path, where);
      cfg.channels[ch.name] = ch;
    }
  }

  // Rules, with the defaults of "defaults"
  Rule defaults;
  if (j.contains("defaults")) {
    if (!j["defaults"].is_object()) {
      throw std::runtime_error("defaults must be an object");
    }
    parseRuleCommon(j["defaults"], defaults, "defaults: ");
  }
  if (!j.contains("rules") || !j["rules"].is_array()) {
    throw std::runtime_error("rules (a list) is missing");
  }
  std::set<std::string> names;
  for (size_t n = 0; n < j["rules"].size(); n++) {
    const json& r = j["rules"][n];
    if (!r.is_object()) {
      throw std::runtime_error("rules[" + std::to_string(n) + "] must be an object");
    }
    Rule rule = parseRule(r, defaults, n);
    if (!names.insert(rule.name).second) {
      throw std::runtime_error("Two rules are named '" + rule.name + "'");
    }
    for (const auto& ch : rule.notify) {
      if (!cfg.channels.count(ch)) {
        // A disabled channel is skipped quietly; an unknown one is an error
        bool disabled = j.contains("channels") && j["channels"].contains(ch);
        if (!disabled) {
          throw std::runtime_error("Rule '" + rule.name + "': no channel named '" + ch + "'");
        }
      }
    }
    if (rule.enable) {
      cfg.rules.push_back(rule);
    }
  }

  if (j.contains("delivery")) {
    const json& d = j["delivery"];
    getIf(d, "retries", cfg.retries, "delivery: ");
    getIf(d, "retry-delay", cfg.retryDelay, "delivery: ");
    getIf(d, "queue-size", cfg.queueSize, "delivery: ");
  }
  getIf(j, "statistics-interval", cfg.statsInterval);
  if (cfg.retries < 1) {
    cfg.retries = 1;
  }
  if (cfg.queueSize < 1) {
    throw std::runtime_error("delivery.queue-size must be at least 1");
  }
  return cfg;
}

DriverConfig
loadConfig(const std::string& path)
{
  return parseConfig(readTextFile(path), path);
}

} // namespace vscpalarm
