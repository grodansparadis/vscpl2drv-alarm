// config.h
//
// The configuration of vscpl2drv-alarm: notification channels, rules and the
// alarm events the driver sends. Read from the JSON file the daemon gives
// the driver (VSCPOpen).
//

#ifndef VSCPL2DRV_ALARM_CONFIG_H
#define VSCPL2DRV_ALARM_CONFIG_H

#include <nlohmann/json.hpp>

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace vscpalarm {

/// "class", "class:type" or "*"; numbers or vscp-class.h/vscp-type.h tokens
struct ClassType {
  int vscpClass = -1;
  int vscpType  = -1;
  bool matches(uint16_t c, uint16_t t) const
  {
    return ((vscpClass < 0) || (vscpClass == c)) && ((vscpType < 0) || (vscpType == t));
  }
};

ClassType
parseClassType(const std::string& text);

/// A class (isClass) or type token, any case; -1 if there is none
int
lookupToken(const std::string& name, bool isClass);

/// The token of a class number, or "" (for {{class-token}} in messages)
std::string
classToken(uint16_t vscpClass);

/// A GUID where any byte can be * (any value)
struct GuidPattern {
  uint8_t guid[16] = { 0 };
  uint8_t mask[16] = { 0 }; ///< 0xff: the byte must match
  bool exact(void) const;   ///< No * bytes
  bool matches(const uint8_t* g) const
  {
    for (int i = 0; i < 16; i++) {
      if ((g[i] & mask[i]) != (guid[i] & mask[i])) {
        return false;
      }
    }
    return true;
  }
};

GuidPattern
parseGuidPattern(const std::string& text);

struct LogSettings {
  bool consoleEnable         = true;
  std::string consoleLevel   = "info";
  std::string consolePattern = "[vscpl2drv-alarm %c] [%^%l%$] %v";
  bool fileEnable            = false;
  std::string fileLevel      = "info";
  std::string filePattern    = "[vscpl2drv-alarm %c] [%^%l%$] %v";
  std::string filePath       = "/var/log/vscp/vscpl2drv-alarm.log";
  uint64_t fileMaxSize       = 5 * 1024 * 1024;
  uint32_t fileMaxFiles      = 7;
};

/// A notification channel: its type and its settings (secrets from
/// "...-file" settings already read)
struct ChannelConfig {
  std::string name;
  std::string type;
  nlohmann::json settings;
};

/// Which events a rule looks at
struct Match {
  std::vector<ClassType> events;  ///< Empty: all
  std::vector<GuidPattern> guids; ///< Empty: all
  std::optional<int> sensorIndex;
  std::optional<int> unit;
  std::optional<int> zone;
  std::optional<int> subzone;
};

enum class ConditionType {
  Measurement, ///< A measurement value outside min..max for 'for' seconds
  Count,       ///< More than 'count' events within 'within' seconds
  Missing      ///< No event within 'within' seconds
};

struct Condition {
  ConditionType type = ConditionType::Measurement;
  std::optional<double> min;
  std::optional<double> max;
  double hysteresis = 0;
  uint32_t forSeconds = 0;
  uint32_t count      = 0;
  uint32_t within     = 0;
};

/// What a rule keeps track of separately
enum class Per {
  Rule,  ///< One state for the rule
  Guid,  ///< One per node (GUID)
  Sensor ///< One per node and sensor index
};

/// The VSCP event the driver sends when an alarm starts and ends
struct AlarmEvent {
  bool enable        = false;
  uint16_t vscpClass = 1;  ///< CLASS1.ALARM
  uint16_t type      = 2;  ///< Alarm occurred
  bool sendClear     = true;
  uint16_t clearClass = 1;  ///< CLASS1.ALARM
  uint16_t clearType = 13; ///< Alarm reset
  uint8_t index      = 0;  ///< Data byte 0 (alarm byte)
  int zone           = -1; ///< Data byte 1; -1: the zone of the event, else 0
  int subzone        = -1; ///< Data byte 2; -1: the subzone of the event, else 0
  std::vector<uint8_t> data; ///< Data bytes instead of index, zone, subzone
  int priority       = 0;  ///< 0 (highest) .. 7
};

struct Rule {
  std::string name;
  bool enable = true;
  Match match;
  Condition condition;
  Per per = Per::Rule;
  std::vector<std::string> notify; ///< Channel names
  std::string message;             ///< Text when the alarm starts (and repeats)
  std::string clearMessage;        ///< Text when it ends
  std::string subject;             ///< E-mail subject
  bool notifyClear     = true;
  uint32_t repeat      = 0; ///< Seconds between reminders while active, 0 none
  uint32_t minInterval = 0; ///< Least seconds between two alarms of the same rule and key
  AlarmEvent event;
};

struct DriverConfig {
  bool debug = false;
  LogSettings logging;
  std::map<std::string, std::string> nodes; ///< GUID (as text) -> name, for {{node}}
  std::map<std::string, ChannelConfig> channels;
  std::vector<Rule> rules;
  uint32_t retries      = 3;    ///< Tries per notification
  uint32_t retryDelay   = 10;   ///< Seconds before the first retry (doubles)
  size_t queueSize      = 1000; ///< Notifications waiting to be sent
  uint32_t statsInterval = 3600; ///< Seconds between statistics in the log, 0 never
};

DriverConfig
loadConfig(const std::string& path);

DriverConfig
parseConfig(const std::string& jsonText, const std::string& path = "");

/// The GUID as text, "FF:FF:...:01"
std::string
guidToString(const uint8_t* guid);

} // namespace vscpalarm

#endif
