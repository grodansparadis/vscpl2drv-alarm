// driver.h
//
// One instance of vscpl2drv-alarm: events from the daemon go through the
// rules; alarms are sent to the notification channels and, when set, as VSCP
// events back to the daemon (VSCPRead).
//

#ifndef VSCPL2DRV_ALARM_DRIVER_H
#define VSCPL2DRV_ALARM_DRIVER_H

#include "channels/channel.h"
#include "config.h"
#include "engine.h"

#include <vscp.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <thread>

namespace spdlog {
class logger;
}

namespace vscpalarm {

class AlarmDriver {
public:
  struct Statistics {
    std::atomic<uint64_t> received{ 0 };
    std::atomic<uint64_t> dropped{ 0 };     ///< Events not looked at: the queue was full
    std::atomic<uint64_t> alarms{ 0 };
    std::atomic<uint64_t> cleared{ 0 };
    std::atomic<uint64_t> sent{ 0 };        ///< Notifications delivered
    std::atomic<uint64_t> failed{ 0 };      ///< Notifications given up
    std::atomic<uint64_t> suppressed{ 0 };  ///< Notifications left out (min-interval)
    std::atomic<uint64_t> events{ 0 };      ///< Alarm events to the daemon
  };

  AlarmDriver();
  ~AlarmDriver();

  /// guid: the driver's GUID (from the daemon), used for the alarm events
  void open(const std::string& configPath, const std::string& guid);
  void open(const DriverConfig& cfg, const std::string& guid);
  void close(void);

  /// An event from the daemon (copied, never blocks)
  void write(const vscpEvent* pev);

  /// An alarm event for the daemon; false after timeoutMs without one.
  /// pev->pdata is allocated with new[] (the daemon frees it)
  bool read(vscpEvent* pev, uint32_t timeoutMs);

  /// Wait until queued events and notifications are done (tests)
  bool waitIdle(uint32_t timeoutMs);

  const Statistics& stats(void) const { return m_stats; }

private:
  struct Job {
    Channel* channel = nullptr;
    Message msg;
    std::string rule;
    uint32_t attempt = 0;
    std::chrono::steady_clock::time_point due;
  };

  void engineLoop(void);
  void deliveryLoop(void);
  void handle(const std::vector<Action>& actions);
  Message messageFor(const Action& a) const;
  void queueEvent(const Action& a);
  void logStats(void);

  DriverConfig m_cfg;
  std::shared_ptr<spdlog::logger> m_log;
  std::map<std::string, std::unique_ptr<Channel>> m_channels;
  std::unique_ptr<Engine> m_engine;
  uint8_t m_guid[16] = { 0 };

  std::mutex m_mutex; ///< m_in, m_out, m_stop
  std::condition_variable m_cvIn;
  std::condition_variable m_cvOut;
  std::deque<EventInfo> m_in;
  std::deque<vscpEvent> m_out; ///< pdata owned (new[])
  bool m_stop = false;
  bool m_open = false;
  size_t m_busy = 0; ///< Events being handled by the engine

  std::mutex m_jobMutex;
  std::condition_variable m_cvJob;
  std::deque<Job> m_jobs;
  size_t m_sending = 0;

  std::thread m_engineThread;
  std::thread m_deliveryThread;
  std::chrono::steady_clock::time_point m_t0;
  std::chrono::steady_clock::time_point m_lastStats;
  Statistics m_stats;
};

} // namespace vscpalarm

#endif
