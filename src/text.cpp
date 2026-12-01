// text.cpp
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

#include "text.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>

namespace vscpalarm {

const std::vector<std::string>&
knownPlaceholders(void)
{
  static const std::vector<std::string> names = {
    "name",     "state",       "time",    "key",   "node",    "guid",  "class", "class-token",
    "type",     "value",       "unit",    "sensorindex", "zone", "subzone", "data",  "min",
    "max",      "for",         "count",   "limit", "within",  "seconds", "duration", "message",
    "subject",  "to"
  };
  return names;
}

namespace {

struct Placeholder {
  size_t begin = 0; ///< Of "{{"
  size_t end   = 0; ///< After "}}"
  std::string name;
  std::string filter;
};

/// The next {{...}} at or after pos; false when there is none
bool
next(const std::string& t, size_t pos, Placeholder& p)
{
  const size_t open = t.find("{{", pos);
  if (std::string::npos == open) {
    return false;
  }
  const size_t close = t.find("}}", open + 2);
  if (std::string::npos == close) {
    return false;
  }
  std::string inner = t.substr(open + 2, close - open - 2);
  auto trim         = [](std::string s) {
    s.erase(0, s.find_first_not_of(" \t"));
    s.erase(s.find_last_not_of(" \t") + 1);
    return s;
  };
  const size_t bar = inner.find('|');
  p.begin          = open;
  p.end            = close + 2;
  p.name           = trim(inner.substr(0, bar));
  p.filter         = (std::string::npos == bar) ? "" : trim(inner.substr(bar + 1));
  return true;
}

} // namespace

std::string
render(const std::string& tmpl, const Vars& vars)
{
  std::string out;
  size_t pos = 0;
  Placeholder p;
  while (next(tmpl, pos, p)) {
    out.append(tmpl, pos, p.begin - pos);
    const auto it       = vars.find(p.name);
    const std::string v = (it == vars.end()) ? std::string() : it->second;
    if ("url" == p.filter) {
      out += urlEncode(v);
    }
    else if ("json" == p.filter) {
      out += jsonEscape(v);
    }
    else {
      out += v;
    }
    pos = p.end;
  }
  out.append(tmpl, pos, std::string::npos);
  return out;
}

void
checkTemplate(const std::string& tmpl, const std::vector<std::string>& extra)
{
  const auto& known = knownPlaceholders();
  size_t pos        = 0;
  Placeholder p;
  while (next(tmpl, pos, p)) {
    if ((std::find(known.begin(), known.end(), p.name) == known.end()) &&
        (std::find(extra.begin(), extra.end(), p.name) == extra.end())) {
      throw std::invalid_argument("unknown placeholder {{" + p.name + "}}");
    }
    if (!p.filter.empty() && ("url" != p.filter) && ("json" != p.filter)) {
      throw std::invalid_argument("unknown filter |" + p.filter + " in {{" + p.name + "|" + p.filter + "}}");
    }
    pos = p.end;
  }
}

std::string
urlEncode(const std::string& s)
{
  static const char digits[] = "0123456789ABCDEF";
  std::string out;
  for (const unsigned char c : s) {
    if (std::isalnum(c) || ('-' == c) || ('_' == c) || ('.' == c) || ('~' == c)) {
      out += static_cast<char>(c);
    }
    else {
      out += '%';
      out += digits[c >> 4];
      out += digits[c & 0x0f];
    }
  }
  return out;
}

std::string
jsonEscape(const std::string& s)
{
  static const char digits[] = "0123456789abcdef";
  std::string out;
  for (const unsigned char c : s) {
    switch (c) {
      case '"':
        out += "\\\"";
        break;
      case '\\':
        out += "\\\\";
        break;
      case '\n':
        out += "\\n";
        break;
      case '\r':
        out += "\\r";
        break;
      case '\t':
        out += "\\t";
        break;
      default:
        if (c < 0x20) {
          out += "\\u00";
          out += digits[c >> 4];
          out += digits[c & 0x0f];
        }
        else {
          out += static_cast<char>(c);
        }
    }
  }
  return out;
}

std::string
formatNumber(double v)
{
  if (!std::isfinite(v)) {
    return "";
  }
  char buf[64];
  for (int precision = 6; precision <= 17; precision++) {
    std::snprintf(buf, sizeof(buf), "%.*g", precision, v);
    if (std::strtod(buf, nullptr) == v) {
      break;
    }
  }
  return buf;
}

} // namespace vscpalarm
