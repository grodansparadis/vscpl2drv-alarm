// test_driver.cpp
//
// The vscpl2drv-alarm library through its driver API (VSCPOpen, VSCPWrite,
// VSCPRead ...), as a VSCP daemon uses it: a measurement out of bounds is
// notified (webhook on a local mock server) and sent as CLASS1.ALARM events
// with the driver's GUID, cleared again, a missing event raises an alarm in
// real time, and a failing notification is tried again.
//
// Usage: test_driver <path to libvscpl2drv-alarm>
//

#include "testutil.h"

#include "mockservers.h"

#include <canal.h>

#include <nlohmann/json.hpp>

#include <chrono>
#include <csignal>
#include <fstream>
#include <thread>

#include <dlfcn.h>

using testutil::check;
using json = nlohmann::json;
using namespace std::chrono;

namespace {

typedef long (*OpenFn)(const char*, const char*);
typedef int (*CloseFn)(long);
typedef int (*WriteFn)(long, const vscpEvent*, unsigned long);
typedef int (*ReadFn)(long, vscpEvent*, unsigned long);

struct Api {
  OpenFn open   = nullptr;
  CloseFn close = nullptr;
  WriteFn write = nullptr;
  ReadFn read   = nullptr;
};

Api
load(const char* path)
{
  Api api;
  void* h = dlopen(path, RTLD_NOW | RTLD_LOCAL);
  if (!h) {
    std::fprintf(stderr, "dlopen: %s\n", dlerror());
    return api;
  }
  api.open  = reinterpret_cast<OpenFn>(dlsym(h, "VSCPOpen"));
  api.close = reinterpret_cast<CloseFn>(dlsym(h, "VSCPClose"));
  api.write = reinterpret_cast<WriteFn>(dlsym(h, "VSCPWrite"));
  api.read  = reinterpret_cast<ReadFn>(dlsym(h, "VSCPRead"));
  return api;
}

const char* DRIVER_GUID = "FF:FF:FF:FF:FF:FF:FF:FE:00:00:00:00:00:00:A1:00";

/// Wait until the mock server has n requests
bool
waitRequests(mock::HttpServer& srv, size_t n, int ms)
{
  const auto end = steady_clock::now() + milliseconds(ms);
  while (steady_clock::now() < end) {
    if (srv.requests().size() >= n) {
      return true;
    }
    std::this_thread::sleep_for(milliseconds(20));
  }
  return false;
}

} // namespace

int
main(int argc, char** argv)
{
  std::signal(SIGPIPE, SIG_IGN);
  if (argc < 2) {
    std::fprintf(stderr, "Usage: test_driver <driver library>\n");
    return 2;
  }
  Api api = load(argv[1]);
  check(api.open && api.close && api.write && api.read, "The driver API is exported");
  if (!api.open) {
    return testutil::result("driver");
  }

  testutil::TempDir dir("vscpalarm-driver");
  mock::HttpServer hook;
  std::ofstream(dir.path("alarm.json")) << json{
    { "logging", { { "console-log-level", "warning" } } },
    { "nodes", { { "FF:FF:FF:FF:FF:FF:FF:FF:00:00:00:00:00:00:00:01", "Freezer" } } },
    { "channels", { { "hook", { { "type", "webhook" }, { "url", hook.url() + "/alarm" } } } } },
    { "delivery", { { "retries", 3 }, { "retry-delay", 1 } } },
    { "rules",
      json::array(
        { { { "name", "Too warm" },
            { "notify", "hook" },
            { "match", { { "events", "VSCP_CLASS1_MEASUREMENT:VSCP_TYPE_MEASUREMENT_TEMPERATURE" } } },
            { "condition", { { "type", "measurement" }, { "max", -15 }, { "hysteresis", 1 } } },
            { "event", { { "index", 7 }, { "zone", 2 }, { "subzone", 3 } } } },
          { { "name", "Heartbeat" },
            { "notify", "hook" },
            { "match", { { "events", "VSCP_CLASS1_INFORMATION:VSCP_TYPE_INFORMATION_NODE_HEARTBEAT" } } },
            { "condition", { { "type", "missing" }, { "within", 2 } } },
            { "message", "{{state}}: no heartbeat for {{seconds}} s" } } }) }
  }.dump(2);

  const long h = api.open(dir.path("alarm.json").c_str(), DRIVER_GUID);
  check(h > 0, "VSCPOpen");

  // A heartbeat now: the missing rule is fine for 2 s
  testutil::TestEvent hb(20, 9, { 0, 0, 0 }, 1);
  api.write(h, hb.get(), 0);

  // Too warm: alarm, a webhook call and an alarm event
  testutil::TestEvent warm(10, 6, testutil::measurementFloat(-10.0f, 1, 0), 1);
  check(CANAL_ERROR_SUCCESS == api.write(h, warm.get(), 0), "VSCPWrite");
  check(waitRequests(hook, 1, 5000), "Webhook called");
  auto r = hook.requests();
  if (!r.empty()) {
    const json b = json::parse(r[0].body, nullptr, false);
    check(r[0].path == "/alarm" && b.is_object() && b["name"] == "Too warm" && b["node"] == "Freezer" && b["value"] == "-10",
          "Webhook body: " + r[0].body.substr(0, 200));
  }
  vscpEvent ev{};
  int rc = api.read(h, &ev, 2000);
  check(CANAL_ERROR_SUCCESS == rc, "VSCPRead gives the alarm event");
  if (CANAL_ERROR_SUCCESS == rc) {
    check(1 == ev.vscp_class && 2 == ev.vscp_type, "CLASS1.ALARM, alarm occurred");
    check(3 == ev.sizeData && ev.pdata && 7 == ev.pdata[0] && 2 == ev.pdata[1] && 3 == ev.pdata[2],
          "Data: index 7, zone 2, subzone 3");
    check(0xFE == ev.GUID[7] && 0xA1 == ev.GUID[14], "The driver's GUID");
    check(ev.timestamp_ns > 0 && 0xffff == ev.year, "Unix ns timestamp");
    delete[] ev.pdata; // As the daemon does
  }

  // Back below the limit by the hysteresis: cleared
  testutil::TestEvent cold(10, 6, testutil::measurementFloat(-20.0f, 1, 0), 1);
  api.write(h, cold.get(), 0);
  ev = vscpEvent{};
  rc = api.read(h, &ev, 2000);
  check(CANAL_ERROR_SUCCESS == rc && 1 == ev.vscp_class && 13 == ev.vscp_type, "Cleared: CLASS1.ALARM, alarm reset");
  delete[] ev.pdata;
  check(waitRequests(hook, 2, 5000), "Cleared is notified");

  // No heartbeat for 2 s: alarm (real time), with the rule's own message
  hook.clear();
  check(waitRequests(hook, 1, 6000), "Missing heartbeat: notified");
  r = hook.requests();
  if (!r.empty()) {
    const json b = json::parse(r[0].body, nullptr, false);
    check(b.is_object() && b["message"].get<std::string>().rfind("ALARM: no heartbeat for ", 0) == 0,
          "Missing heartbeat message: " + r[0].body.substr(0, 200));
  }
  check(CANAL_ERROR_TIMEOUT == api.read(h, &ev, 100), "No event for a rule without 'event'");

  // The webhook fails once (503): sent again after retry-delay
  hook.clear();
  hook.respond(503, "busy");
  api.write(h, warm.get(), 0);
  check(waitRequests(hook, 1, 5000), "First try");
  hook.respond(200, "{}");
  check(waitRequests(hook, 2, 5000), "Second try after the 503");

  check(CANAL_ERROR_SUCCESS == api.close(h), "VSCPClose");

  // A configuration error: VSCPOpen fails
  std::ofstream(dir.path("bad.json")) << "{ \"rules\": [ { \"condition\": { \"type\": \"often\" } } ] }";
  check(0 == api.open(dir.path("bad.json").c_str(), DRIVER_GUID), "A bad configuration: VSCPOpen fails");

  return testutil::result("driver");
}
