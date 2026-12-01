// driver.cpp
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

#include "driver.h"

#ifdef _WIN32
#include <winsock2.h> // vscphelper.h uses Windows types (HANDLE)
#include <windows.h>
#endif
#include <vscphelper.h>

#include <spdlog/sinks/rotating_file_sink.h>
#include <spdlog/sinks/stdout_color_sinks.h>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <cstring>
#include <ctime>

using namespace std::chrono;

namespace vscpalarm {

namespace {

constexpr size_t kInQueue = 10000;  ///< Events waiting for the engine
constexpr size_t kOutQueue = 1000;  ///< Alarm events waiting for the daemon

std::shared_ptr<spdlog::logger>
makeLogger(const LogSettings& ls)
{
  std::vector<spdlog::sink_ptr> sinks;
  if (ls.consoleEnable) {
    auto console = std::make_shared<spdlog::sinks::stdout_color_sink_mt>();
    console->set_level(spdlog::level::from_str(ls.consoleLevel));
    console->set_pattern(ls.consolePattern);
    sinks.push_back(console);
  }
  if (ls.fileEnable) {
    try {
      auto file = std::make_shared<spdlog::sinks::rotating_file_sink_mt>(ls.filePath, ls.fileMaxSize, ls.fileMaxFiles);
      file->set_level(spdlog::level::from_str(ls.fileLevel));
      file->set_pattern(ls.filePattern);
      sinks.push_back(file);
    }
    catch (const spdlog::spdlog_ex& e) {
      std::fprintf(stderr, "[vscpl2drv-alarm] Can not open the log file %s: %s\n", ls.filePath.c_str(), e.what());
    }
  }
  // Not registered: each driver instance has its own logger
  auto logger = std::make_shared<spdlog::logger>("vscpl2drv-alarm", sinks.begin(), sinks.end());
  logger->set_level(spdlog::level::trace); // The sinks decide
  logger->flush_on(spdlog::level::info);
  return logger;
}

/// Local time for {{time}}
std::string
localTime(void)
{
  const std::time_t t = std::time(nullptr);
  std::tm tm{};
#ifdef _WIN32
  localtime_s(&tm, &t);
#else
  localtime_r(&t, &tm);
#endif
  char buf[32];
  std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", &tm);
  return buf;
}

const char*
defaultMessage(ConditionType type, ActionKind kind)
{
  if (ActionKind::Cleared == kind) {
    switch (type) {
      case ConditionType::Measurement:
        return "{{state}}: {{name}} - {{node}}, sensor {{sensorindex}}: {{value}} (after {{duration}} s)";
      case ConditionType::Count:
        return "{{state}}: {{name}} - {{node}} (after {{duration}} s)";
      case ConditionType::Missing:
      default:
        return "{{state}}: {{name}} - {{node}} sends again (after {{duration}} s)";
    }
  }
  switch (type) {
    case ConditionType::Measurement:
      return "{{state}}: {{name}} - {{node}}, sensor {{sensorindex}}: {{value}} (limits {{min}} .. {{max}}) at {{time}}";
    case ConditionType::Count:
      return "{{state}}: {{name}} - {{node}} sent class {{class}} type {{type}} more than {{limit}} times within "
             "{{within}} s at {{time}}";
    case ConditionType::Missing:
    default:
      return "{{state}}: {{name}} - nothing from {{node}} for {{seconds}} s at {{time}}";
  }
}

} // namespace

AlarmDriver::AlarmDriver() = default;

AlarmDriver::~AlarmDriver()
{
  close();
}

void
AlarmDriver::open(const std::string& configPath, const std::string& guid)
{
  open(loadConfig(configPath), guid);
}

void
AlarmDriver::open(const DriverConfig& cfg, const std::string& guid)
{
  close();
  m_cfg = cfg;
  m_log = makeLogger(cfg.logging);
  std::memset(m_guid, 0, sizeof(m_guid));
  if (!guid.empty() && ("-" != guid)) {
    if (!vscp_getGuidFromStringToArray(m_guid, guid)) {
      throw std::runtime_error("The driver GUID is not valid: " + guid);
    }
  }

  // Channels: settings checked now, so a mistake shows when the daemon starts
  m_channels.clear();
  for (const auto& [name, ch] : m_cfg.channels) {
    m_channels[name] = makeChannel(ch);
  }
  for (const auto& rule : m_cfg.rules) {
    for (const auto* t : { &rule.message, &rule.clearMessage, &rule.subject }) {
      try {
        checkTemplate(*t);
      }
      catch (const std::invalid_argument& e) {
        throw std::runtime_error("Rule '" + rule.name + "': " + e.what());
      }
    }
  }
  m_engine = std::make_unique<Engine>(m_cfg, localTime);

  m_stop      = false;
  m_open      = true;
  m_t0        = steady_clock::now();
  m_lastStats = m_t0;
  size_t withEvents = 0;
  for (const auto& r : m_cfg.rules) {
    withEvents += r.event.enable ? 1 : 0;
  }
  m_log->info("Started: {} rules ({} send alarm events), {} channels", m_cfg.rules.size(), withEvents,
              m_channels.size());
  m_engineThread   = std::thread(&AlarmDriver::engineLoop, this);
  m_deliveryThread = std::thread(&AlarmDriver::deliveryLoop, this);
}

void
AlarmDriver::close(void)
{
  if (!m_open) {
    return;
  }
  {
    std::lock_guard<std::mutex> lk(m_mutex);
    m_stop = true;
  }
  m_cvIn.notify_all();
  m_cvOut.notify_all();
  if (m_engineThread.joinable()) {
    m_engineThread.join();
  }
  {
    std::lock_guard<std::mutex> lk(m_jobMutex);
  }
  m_cvJob.notify_all();
  if (m_deliveryThread.joinable()) {
    m_deliveryThread.join();
  }
  {
    std::lock_guard<std::mutex> lk(m_mutex);
    for (auto& ev : m_out) {
      delete[] ev.pdata;
    }
    m_out.clear();
    m_in.clear();
  }
  logStats();
  m_log->info("Stopped");
  m_log->flush();
  m_engine.reset();
  m_channels.clear();
  m_open = false;
}

void
AlarmDriver::write(const vscpEvent* pev)
{
  m_stats.received++;
  if (m_cfg.rules.empty()) {
    return;
  }
  EventInfo e = eventInfo(pev);
  {
    std::lock_guard<std::mutex> lk(m_mutex);
    if (m_in.size() >= kInQueue) {
      m_stats.dropped++;
      return;
    }
    m_in.push_back(std::move(e));
  }
  m_cvIn.notify_one();
}

bool
AlarmDriver::read(vscpEvent* pev, uint32_t timeoutMs)
{
  std::unique_lock<std::mutex> lk(m_mutex);
  m_cvOut.wait_for(lk, milliseconds(timeoutMs), [this] { return m_stop || !m_out.empty(); });
  if (m_out.empty()) {
    return false;
  }
  *pev = m_out.front(); // pdata goes to the caller
  m_out.pop_front();
  return true;
}

bool
AlarmDriver::waitIdle(uint32_t timeoutMs)
{
  const auto end = steady_clock::now() + milliseconds(timeoutMs);
  while (steady_clock::now() < end) {
    bool idle = false;
    {
      std::lock_guard<std::mutex> lk(m_mutex);
      std::lock_guard<std::mutex> lk2(m_jobMutex);
      idle = m_in.empty() && (0 == m_busy) && m_jobs.empty() && (0 == m_sending);
    }
    if (idle) {
      return true;
    }
    std::this_thread::sleep_for(milliseconds(10));
  }
  return false;
}

void
AlarmDriver::engineLoop(void)
{
  for (;;) {
    std::deque<EventInfo> batch;
    {
      std::unique_lock<std::mutex> lk(m_mutex);
      m_cvIn.wait_for(lk, milliseconds(250), [this] { return m_stop || !m_in.empty(); });
      if (m_stop) {
        return;
      }
      batch.swap(m_in);
      m_busy = batch.size();
    }
    const double now = duration<double>(steady_clock::now() - m_t0).count();
    for (const auto& e : batch) {
      handle(m_engine->event(e, now));
    }
    handle(m_engine->tick(now));
    {
      std::lock_guard<std::mutex> lk(m_mutex);
      m_busy = 0;
    }
    if (m_cfg.statsInterval && (steady_clock::now() - m_lastStats >= seconds(m_cfg.statsInterval))) {
      m_lastStats = steady_clock::now();
      logStats();
    }
  }
}

Message
AlarmDriver::messageFor(const Action& a) const
{
  const Rule& rule = *a.rule;
  Message msg;
  msg.vars = a.vars;
  std::string tmpl;
  if (ActionKind::Cleared == a.kind) {
    tmpl = rule.clearMessage.empty() ? defaultMessage(rule.condition.type, a.kind) : rule.clearMessage;
  }
  else {
    tmpl = rule.message.empty() ? defaultMessage(rule.condition.type, a.kind) : rule.message;
  }
  msg.text    = render(tmpl, a.vars);
  msg.subject = render(rule.subject.empty() ? "{{state}}: {{name}}" : rule.subject, a.vars);
  return msg;
}

void
AlarmDriver::handle(const std::vector<Action>& actions)
{
  for (const auto& a : actions) {
    const Rule& rule = *a.rule;
    const std::string where = a.key.empty() ? "" : " (" + a.key + ")";
    switch (a.kind) {
      case ActionKind::Alarm:
        m_stats.alarms++;
        m_log->warn("ALARM {}{}", rule.name, where);
        break;
      case ActionKind::Reminder:
        m_log->info("Still active: {}{}", rule.name, where);
        break;
      case ActionKind::Cleared:
        m_stats.cleared++;
        m_log->info("Cleared: {}{}", rule.name, where);
        break;
    }
    if (rule.event.enable && ((ActionKind::Alarm == a.kind) || ((ActionKind::Cleared == a.kind) && rule.event.sendClear))) {
      queueEvent(a);
    }
    if (!a.notify) {
      if (!rule.notify.empty()) {
        m_stats.suppressed++;
        m_log->info("Not notified (min-interval {} s): {}{}", rule.minInterval, rule.name, where);
      }
      continue;
    }
    if (rule.notify.empty()) {
      continue;
    }
    const Message msg = messageFor(a);
    std::lock_guard<std::mutex> lk(m_jobMutex);
    for (const auto& name : rule.notify) {
      auto it = m_channels.find(name);
      if (it == m_channels.end()) {
        continue; // A disabled channel
      }
      if (m_jobs.size() >= m_cfg.queueSize) {
        m_stats.failed++;
        m_log->error("Notification queue full ({}): not sent to {}: {}", m_cfg.queueSize, name, msg.text);
        continue;
      }
      Job job;
      job.channel = it->second.get();
      job.msg     = msg;
      job.rule    = rule.name;
      job.due     = steady_clock::now();
      m_jobs.push_back(std::move(job));
    }
    m_cvJob.notify_one();
  }
}

void
AlarmDriver::queueEvent(const Action& a)
{
  const AlarmEvent& ae = a.rule->event;
  const bool clear     = (ActionKind::Cleared == a.kind);
  vscpEvent ev;
  std::memset(&ev, 0, sizeof(ev));
  ev.head         = static_cast<uint16_t>((ae.priority & 7) << 5) | VSCP_HEADER16_FRAME_VERSION_UNIX_NS;
  ev.year         = 0xffff;
  ev.month        = 0xff;
  ev.timestamp_ns = static_cast<uint64_t>(duration_cast<nanoseconds>(system_clock::now().time_since_epoch()).count());
  ev.vscp_class   = clear ? ae.clearClass : ae.vscpClass;
  ev.vscp_type    = clear ? ae.clearType : ae.type;
  std::memcpy(ev.GUID, m_guid, 16);
  ev.sizeData = static_cast<uint16_t>(a.eventData.size());
  ev.pdata    = nullptr;
  if (ev.sizeData) {
    ev.pdata = new uint8_t[ev.sizeData];
    std::memcpy(ev.pdata, a.eventData.data(), ev.sizeData);
  }
  {
    std::lock_guard<std::mutex> lk(m_mutex);
    if (m_out.size() >= kOutQueue) {
      // Nobody reads them: drop the oldest
      delete[] m_out.front().pdata;
      m_out.pop_front();
      m_log->warn("Alarm events are not read by the daemon: dropped the oldest");
    }
    m_out.push_back(ev);
  }
  m_stats.events++;
  m_cvOut.notify_one();
}

void
AlarmDriver::deliveryLoop(void)
{
  steady_clock::time_point stopBy{};
  for (;;) {
    Job job;
    {
      std::unique_lock<std::mutex> lk(m_jobMutex);
      for (;;) {
        bool stopping = false;
        {
          std::lock_guard<std::mutex> lk2(m_mutex);
          stopping = m_stop;
        }
        if (stopping && (stopBy == steady_clock::time_point{})) {
          stopBy = steady_clock::now() + seconds(10); // Time to send what is queued
        }
        if (stopping && (m_jobs.empty() || (steady_clock::now() > stopBy))) {
          for (const auto& j : m_jobs) {
            m_stats.failed++;
            m_log->error("Stopped before it was sent to {}: {}", j.channel->name(), j.msg.text);
          }
          m_jobs.clear();
          return;
        }
        // The first job that is due
        auto it = std::min_element(m_jobs.begin(), m_jobs.end(),
                                   [](const Job& a, const Job& b) { return a.due < b.due; });
        if ((it != m_jobs.end()) && (it->due <= steady_clock::now())) {
          job = std::move(*it);
          m_jobs.erase(it);
          m_sending++;
          break;
        }
        const auto wait = (it != m_jobs.end()) ? std::min(it->due - steady_clock::now(), steady_clock::duration(seconds(1)))
                                               : steady_clock::duration(milliseconds(250));
        m_cvJob.wait_for(lk, wait);
      }
    }
    try {
      job.channel->send(job.msg);
      m_stats.sent++;
      m_log->info("Sent to {} ({}): {}", job.channel->name(), job.channel->type(), job.rule);
    }
    catch (const std::exception& e) {
      const auto* ce   = dynamic_cast<const ChannelError*>(&e);
      const bool retry = (nullptr == ce) || ce->retry();
      job.attempt++;
      if (retry && (job.attempt < m_cfg.retries)) {
        const auto delay = seconds(static_cast<long>(m_cfg.retryDelay) << (job.attempt - 1));
        m_log->warn("Sending to {} failed (try {} of {}), again in {} s: {}", job.channel->name(), job.attempt,
                    m_cfg.retries, delay.count(), e.what());
        job.due = steady_clock::now() + delay;
        std::lock_guard<std::mutex> lk(m_jobMutex);
        m_jobs.push_back(std::move(job));
      }
      else {
        m_stats.failed++;
        m_log->error("Sending to {} failed, given up: {}", job.channel->name(), e.what());
      }
    }
    {
      std::lock_guard<std::mutex> lk(m_jobMutex);
      m_sending--;
    }
  }
}

void
AlarmDriver::logStats(void)
{
  m_log->info("received {}, dropped {}, alarms {}, cleared {}, notifications sent {}, failed {}, not sent "
              "(min-interval) {}, alarm events {}; active now {}",
              m_stats.received.load(), m_stats.dropped.load(), m_stats.alarms.load(), m_stats.cleared.load(),
              m_stats.sent.load(), m_stats.failed.load(), m_stats.suppressed.load(), m_stats.events.load(),
              m_engine ? m_engine->activeAlarms() : 0);
}

} // namespace vscpalarm
