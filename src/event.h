// event.h
//
// What vscpl2drv-alarm needs from a VSCP event: who sent it, what it is and,
// for measurements, the value, unit, sensor index, zone and subzone.
//

#ifndef VSCPL2DRV_ALARM_EVENT_H
#define VSCPL2DRV_ALARM_EVENT_H

#include <vscp.h>

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace vscpalarm {

struct EventInfo {
  uint16_t vscpClass = 0;
  uint16_t vscpType  = 0;
  std::array<uint8_t, 16> guid{};
  std::string guidText; ///< "FF:FF:...:01"
  std::vector<uint8_t> data;
  bool measurement = false; ///< value/unit/sensorIndex are set
  double value     = 0;
  int unit         = 0;
  int sensorIndex  = 0;
  int zone         = -1; ///< -1: the event has none
  int subzone      = -1;
};

/// The information of a VSCP event (decoded with the VSCP helper library)
EventInfo
eventInfo(const vscpEvent* pev);

/// The data bytes as hex, "0A1BFF"
std::string
toHex(const std::vector<uint8_t>& bytes);

} // namespace vscpalarm

#endif
