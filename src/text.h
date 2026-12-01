// text.h
//
// Message templates: {{name}} is replaced by the value of name.
// {{name|url}} URL-encodes it (for form bodies and URLs), {{name|json}}
// escapes it for inside a JSON string.
//

#ifndef VSCPL2DRV_ALARM_TEXT_H
#define VSCPL2DRV_ALARM_TEXT_H

#include <map>
#include <string>
#include <vector>

namespace vscpalarm {

using Vars = std::map<std::string, std::string>;

/// The placeholder names that messages can use
const std::vector<std::string>&
knownPlaceholders(void);

/// The template with every {{name}} replaced; an unknown name gives ""
std::string
render(const std::string& tmpl, const Vars& vars);

/// Throws std::invalid_argument naming the first unknown placeholder or filter
void
checkTemplate(const std::string& tmpl, const std::vector<std::string>& extra = {});

std::string
urlEncode(const std::string& s);

std::string
jsonEscape(const std::string& s);

/// A number as short as it can be written ("21.5", "1e+20")
std::string
formatNumber(double v);

} // namespace vscpalarm

#endif
