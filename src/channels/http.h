// http.h
//
// HTTP and SMTP with libcurl, for the notification channels.
//

#ifndef VSCPL2DRV_ALARM_HTTP_H
#define VSCPL2DRV_ALARM_HTTP_H

#include <string>
#include <vector>

namespace vscpalarm {

struct HttpRequest {
  std::string method = "POST";
  std::string url;
  std::vector<std::string> headers; ///< "Name: value"
  std::string body;
  std::string user;     ///< Basic authentication when set
  std::string password;
  long timeout   = 30;  ///< Seconds
  bool tlsVerify = true;
};

struct HttpResponse {
  long status = 0;
  std::string body;
};

/// Throws ChannelError when the server can not be reached; any HTTP status
/// is returned
HttpResponse
httpSend(const HttpRequest& req);

/// httpSend, and a ChannelError for a status that is not 2xx (no retry for 4xx
/// other than 408 and 429)
HttpResponse
httpSendOk(const HttpRequest& req, const std::string& what);

struct MailRequest {
  std::string url; ///< smtp://host:587 or smtps://host:465
  std::string user;
  std::string password;
  bool startTls = true; ///< smtp://: require STARTTLS
  bool tlsVerify = true;
  std::string from;
  std::vector<std::string> to;
  std::string subject;
  std::string text;
  long timeout = 30;
};

void
mailSend(const MailRequest& req);

} // namespace vscpalarm

#endif
