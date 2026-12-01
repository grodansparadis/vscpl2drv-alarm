// engine.h
//
// The rules of vscpl2drv-alarm. Events and the passing of time go in,
// actions (alarm, reminder, cleared) come out. Time is given by the caller
// (seconds, monotonic), so the engine can be tested without waiting.
//
// A rule keeps a state per key (the rule, a node or a node's sensor, see
// "per"):
//
//   normal --(condition true)--> pending --(for 'for' seconds)--> active
//      ^                            |                               |
//      +----(condition false)-------+-------(condition false)-------+
//
// Count and missing conditions have no pending time: they are active as
// soon as they are true.
//

#ifndef VSCPL2DRV_ALARM_ENGINE_H
#define VSCPL2DRV_ALARM_ENGINE_H

#include "config.h"
#include "event.h"
#include "text.h"

#include <deque>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace vscpalarm {

enum class ActionKind {
  Alarm,    ///< The alarm started
  Reminder, ///< Still active (repeat)
  Cleared   ///< The alarm ended
};

struct Action {
  ActionKind kind = ActionKind::Alarm;
  const Rule* rule = nullptr;
  std::string key;
  bool notify = true; ///< false: rate limited (min-interval), only the event is sent
  Vars vars;          ///< For the messages
  std::vector<uint8_t> eventData; ///< Data of the alarm event (when rule->event.enable)
};

const char*
actionName(ActionKind kind);

class Engine {
public:
  /// wallClock gives the text of {{time}} (now, local time)
  Engine(const DriverConfig& cfg, std::function<std::string()> wallClock);

  /// An event received at time now (seconds); the actions it causes
  std::vector<Action> event(const EventInfo& ev, double now);

  /// Timers: pending conditions, missing events, count windows, reminders
  std::vector<Action> tick(double now);

  /// The keys and states, for the statistics in the log
  size_t activeAlarms(void) const;

private:
  enum class State { Normal, Pending, Active };

  struct KeyState {
    State state       = State::Normal;
    double since      = 0;  ///< Pending/active since
    double lastSeen   = -1; ///< Last matching event, -1 never
    double lastNotify = -1e300;
    double lastReminder = 0;
    std::deque<double> hits; ///< Count conditions: times within the window
    EventInfo last;          ///< The last matching event
    bool haveEvent = false;
  };

  struct RuleState {
    const Rule* rule = nullptr;
    std::map<std::string, KeyState> keys;
  };

  bool matches(const Rule& rule, const EventInfo& ev) const;
  std::string keyOf(const Rule& rule, const EventInfo& ev) const;
  bool outside(const Rule& rule, double value) const;
  bool inside(const Rule& rule, double value) const; ///< With hysteresis
  void evaluate(RuleState& rs, const std::string& key, KeyState& ks, double now, std::vector<Action>& out);
  void activate(RuleState& rs, const std::string& key, KeyState& ks, double now, std::vector<Action>& out);
  void clear(RuleState& rs, const std::string& key, KeyState& ks, double now, std::vector<Action>& out);
  Action makeAction(ActionKind kind, const Rule& rule, const std::string& key, const KeyState& ks, double now) const;

  const DriverConfig& m_cfg;
  std::function<std::string()> m_wallClock;
  std::vector<RuleState> m_rules;
  double m_start = -1;
};

} // namespace vscpalarm

#endif
