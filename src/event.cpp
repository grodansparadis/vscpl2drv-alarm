// event.cpp
//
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

#include "event.h"
#include "config.h"

#ifdef _WIN32
#include <winsock2.h> // vscphelper.h uses Windows types (HANDLE)
#include <windows.h>
#endif
#include <vscphelper.h>

#include <cmath>
#include <cstring>

namespace vscpalarm {

EventInfo
eventInfo(const vscpEvent* pev)
{
  EventInfo e;
  e.vscpClass = pev->vscp_class;
  e.vscpType  = pev->vscp_type;
  std::memcpy(e.guid.data(), pev->GUID, 16);
  e.guidText = guidToString(pev->GUID);
  if ((nullptr != pev->pdata) && pev->sizeData) {
    e.data.assign(pev->pdata, pev->pdata + pev->sizeData);
  }
  if (vscp_isMeasurement(pev)) {
    double value = 0;
    if (vscp_getMeasurementAsDouble(&value, pev) && std::isfinite(value)) {
      e.measurement = true;
      e.value       = value;
      const int unit  = vscp_getMeasurementUnit(pev);
      const int index = vscp_getMeasurementSensorIndex(pev);
      e.unit          = (unit >= 0) ? unit : 0;
      e.sensorIndex   = (index >= 0) ? index : 0;
    }
    const int zone    = vscp_getMeasurementZone(pev);
    const int subzone = vscp_getMeasurementSubZone(pev);
    if (zone >= 0) {
      e.zone = zone;
    }
    if (subzone >= 0) {
      e.subzone = subzone;
    }
  }
  else if (nullptr != pev->pdata) {
    // CLASS1.ALARM, SECURITY, INFORMATION and CONTROL events have index,
    // zone, subzone in data bytes 0..2 (CLASS2.LEVEL1: after the GUID)
    uint16_t cls   = pev->vscp_class;
    size_t offset  = 0;
    if ((cls >= 512) && (cls < 1024)) {
      cls -= 512;
      offset = 16;
    }
    if (((VSCP_CLASS1_ALARM == cls) || (VSCP_CLASS1_SECURITY == cls) || (VSCP_CLASS1_INFORMATION == cls) ||
         (VSCP_CLASS1_CONTROL == cls)) &&
        (pev->sizeData >= offset + 3)) {
      e.zone    = pev->pdata[offset + 1];
      e.subzone = pev->pdata[offset + 2];
    }
  }
  return e;
}

std::string
toHex(const std::vector<uint8_t>& bytes)
{
  static const char digits[] = "0123456789ABCDEF";
  std::string out;
  out.reserve(bytes.size() * 2);
  for (const uint8_t b : bytes) {
    out += digits[b >> 4];
    out += digits[b & 0x0f];
  }
  return out;
}

} // namespace vscpalarm
