// engine.cpp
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

#include "engine.h"

#include <algorithm>
#include <cmath>

namespace vscpalarm {

const char*
actionName(ActionKind kind)
{
  switch (kind) {
    case ActionKind::Alarm:
      return "ALARM";
    case ActionKind::Reminder:
      return "STILL ACTIVE";
    case ActionKind::Cleared:
    default:
      return "CLEARED";
  }
}

Engine::Engine(const DriverConfig& cfg, std::function<std::string()> wallClock)
  : m_cfg(cfg)
  , m_wallClock(std::move(wallClock))
{
  for (const auto& rule : cfg.rules) {
    RuleState rs;
    rs.rule = &rule;
    if (ConditionType::Missing == rule.condition.type) {
      // Watched from the start, also if they never send anything: the rule
      // itself, or the nodes given in full in match.guids
      if (Per::Rule == rule.per) {
        rs.keys[""];
      }
      else {
        for (const auto& g : rule.match.guids) {
          if (!g.exact()) {
            continue;
          }
          std::string key = guidToString(g.guid);
          if (Per::Sensor == rule.per) {
            if (!rule.match.sensorIndex) {
              continue; // The sensor is not known before an event
            }
            key += "/" + std::to_string(*rule.match.sensorIndex);
          }
          KeyState& ks = rs.keys[key];
          std::copy(g.guid, g.guid + 16, ks.last.guid.begin());
          ks.last.guidText = guidToString(g.guid);
          if (rule.match.sensorIndex) {
            ks.last.sensorIndex = *rule.match.sensorIndex;
          }
        }
      }
    }
    m_rules.push_back(std::move(rs));
  }
}

bool
Engine::matches(const Rule& rule, const EventInfo& ev) const
{
  const Match& m = rule.match;
  if (!m.events.empty() &&
      std::none_of(m.events.begin(), m.events.end(),
                   [&](const ClassType& ct) { return ct.matches(ev.vscpClass, ev.vscpType); })) {
    return false;
  }
  if (!m.guids.empty() &&
      std::none_of(m.guids.begin(), m.guids.end(), [&](const GuidPattern& g) { return g.matches(ev.guid.data()); })) {
    return false;
  }
  const bool needMeasurement =
    (ConditionType::Measurement == rule.condition.type) || m.sensorIndex.has_value() || m.unit.has_value();
  if (needMeasurement && !ev.measurement) {
    return false;
  }
  if (m.sensorIndex && (*m.sensorIndex != ev.sensorIndex)) {
    return false;
  }
  if (m.unit && (*m.unit != ev.unit)) {
    return false;
  }
  if (m.zone && (*m.zone != ev.zone)) {
    return false;
  }
  if (m.subzone && (*m.subzone != ev.subzone)) {
    return false;
  }
  return true;
}

std::string
Engine::keyOf(const Rule& rule, const EventInfo& ev) const
{
  switch (rule.per) {
    case Per::Guid:
      return ev.guidText;
    case Per::Sensor:
      return ev.guidText + "/" + std::to_string(ev.sensorIndex);
    case Per::Rule:
    default:
      return "";
  }
}

bool
Engine::outside(const Rule& rule, double value) const
{
  const Condition& c = rule.condition;
  return (c.min && (value < *c.min)) || (c.max && (value > *c.max));
}

bool
Engine::inside(const Rule& rule, double value) const
{
  const Condition& c = rule.condition;
  return (!c.min || (value >= *c.min + c.hysteresis)) && (!c.max || (value <= *c.max - c.hysteresis));
}

std::vector<Action>
Engine::event(const EventInfo& ev, double now)
{
  if (m_start < 0) {
    m_start = now;
  }
  std::vector<Action> out;
  for (auto& rs : m_rules) {
    const Rule& rule = *rs.rule;
    if (!matches(rule, ev)) {
      continue;
    }
    const std::string key = keyOf(rule, ev);
    KeyState& ks          = rs.keys[key];
    ks.lastSeen           = now;
    ks.last               = ev;
    ks.haveEvent          = true;

    switch (rule.condition.type) {
      case ConditionType::Measurement:
        if (outside(rule, ev.value)) {
          if (State::Normal == ks.state) {
            ks.state = State::Pending;
            ks.since = now;
          }
          evaluate(rs, key, ks, now, out);
        }
        else if (State::Pending == ks.state) {
          ks.state = State::Normal; // Back within the limits before 'for' passed
        }
        else if ((State::Active == ks.state) && inside(rule, ev.value)) {
          clear(rs, key, ks, now, out);
        }
        break;

      case ConditionType::Count:
        ks.hits.push_back(now);
        while (!ks.hits.empty() && (ks.hits.front() <= now - rule.condition.within)) {
          ks.hits.pop_front();
        }
        if ((State::Active != ks.state) && (ks.hits.size() > rule.condition.count)) {
          activate(rs, key, ks, now, out);
        }
        break;

      case ConditionType::Missing:
        if (State::Active == ks.state) {
          clear(rs, key, ks, now, out); // It is here again
        }
        break;
    }
  }
  return out;
}

std::vector<Action>
Engine::tick(double now)
{
  if (m_start < 0) {
    m_start = now;
  }
  std::vector<Action> out;
  for (auto& rs : m_rules) {
    const Rule& rule = *rs.rule;
    for (auto& [key, ks] : rs.keys) {
      switch (rule.condition.type) {
        case ConditionType::Measurement:
          if (State::Pending == ks.state) {
            evaluate(rs, key, ks, now, out);
          }
          break;

        case ConditionType::Count:
          while (!ks.hits.empty() && (ks.hits.front() <= now - rule.condition.within)) {
            ks.hits.pop_front();
          }
          if ((State::Active == ks.state) && (ks.hits.size() <= rule.condition.count)) {
            clear(rs, key, ks, now, out);
          }
          break;

        case ConditionType::Missing: {
          const double from = (ks.lastSeen >= 0) ? ks.lastSeen : m_start;
          if ((State::Active != ks.state) && (now - from >= rule.condition.within)) {
            activate(rs, key, ks, now, out);
          }
          break;
        }
      }
      if ((State::Active == ks.state) && rule.repeat && (now - ks.lastReminder >= rule.repeat)) {
        ks.lastReminder = now;
        Action a        = makeAction(ActionKind::Reminder, rule, key, ks, now);
        out.push_back(std::move(a));
      }
    }
  }
  return out;
}

void
Engine::evaluate(RuleState& rs, const std::string& key, KeyState& ks, double now, std::vector<Action>& out)
{
  if ((State::Pending == ks.state) && (now - ks.since >= rs.rule->condition.forSeconds)) {
    activate(rs, key, ks, now, out);
  }
}

void
Engine::activate(RuleState& rs, const std::string& key, KeyState& ks, double now, std::vector<Action>& out)
{
  const Rule& rule = *rs.rule;
  if (State::Pending != ks.state) {
    ks.since = now;
  }
  ks.state        = State::Active;
  ks.lastReminder = now;
  Action a        = makeAction(ActionKind::Alarm, rule, key, ks, now);
  a.notify        = (now - ks.lastNotify >= rule.minInterval);
  if (a.notify) {
    ks.lastNotify = now;
  }
  out.push_back(std::move(a));
}

void
Engine::clear(RuleState& rs, const std::string& key, KeyState& ks, double now, std::vector<Action>& out)
{
  const Rule& rule = *rs.rule;
  Action a         = makeAction(ActionKind::Cleared, rule, key, ks, now);
  a.notify         = rule.notifyClear;
  ks.state         = State::Normal;
  ks.hits.clear();
  out.push_back(std::move(a));
}

Action
Engine::makeAction(ActionKind kind, const Rule& rule, const std::string& key, const KeyState& ks, double now) const
{
  Action a;
  a.kind = kind;
  a.rule = &rule;
  a.key  = key;

  const EventInfo& ev = ks.last;
  const Condition& c  = rule.condition;
  Vars& v             = a.vars;
  v["name"]           = rule.name;
  v["state"]          = actionName(kind);
  v["time"]           = m_wallClock ? m_wallClock() : "";
  v["key"]            = key;
  v["guid"]           = ev.guidText;
  const auto node     = m_cfg.nodes.find(ev.guidText);
  v["node"]           = (node != m_cfg.nodes.end()) ? node->second : ev.guidText;
  if (ks.haveEvent) {
    v["class"]       = std::to_string(ev.vscpClass);
    v["class-token"] = classToken(ev.vscpClass);
    v["type"]        = std::to_string(ev.vscpType);
    v["data"]        = toHex(ev.data);
    if (ev.measurement) {
      v["value"]       = formatNumber(ev.value);
      v["unit"]        = std::to_string(ev.unit);
      v["sensorindex"] = std::to_string(ev.sensorIndex);
    }
    if (ev.zone >= 0) {
      v["zone"] = std::to_string(ev.zone);
    }
    if (ev.subzone >= 0) {
      v["subzone"] = std::to_string(ev.subzone);
    }
  }
  else if (Per::Sensor == rule.per) {
    v["sensorindex"] = std::to_string(ev.sensorIndex);
  }
  if (c.min) {
    v["min"] = formatNumber(*c.min);
  }
  if (c.max) {
    v["max"] = formatNumber(*c.max);
  }
  v["for"]    = std::to_string(c.forSeconds);
  v["limit"]  = std::to_string(c.count);
  v["within"] = std::to_string(c.within);
  v["count"]  = std::to_string(ks.hits.size());
  const double from = (ks.lastSeen >= 0) ? ks.lastSeen : m_start;
  v["seconds"]  = std::to_string(static_cast<long long>(std::floor(now - from)));
  v["duration"] = std::to_string(static_cast<long long>(std::floor(now - ks.since)));

  // The alarm event
  const AlarmEvent& ae = rule.event;
  if (ae.enable) {
    if (!ae.data.empty()) {
      a.eventData = ae.data;
    }
    else {
      const int zone    = (ae.zone >= 0) ? ae.zone : ((ev.zone >= 0) ? ev.zone : 0);
      const int subzone = (ae.subzone >= 0) ? ae.subzone : ((ev.subzone >= 0) ? ev.subzone : 0);
      a.eventData       = { ae.index, static_cast<uint8_t>(zone), static_cast<uint8_t>(subzone) };
    }
  }
  return a;
}

size_t
Engine::activeAlarms(void) const
{
  size_t n = 0;
  for (const auto& rs : m_rules) {
    for (const auto& [key, ks] : rs.keys) {
      if (State::Active == ks.state) {
        n++;
      }
    }
  }
  return n;
}

} // namespace vscpalarm
