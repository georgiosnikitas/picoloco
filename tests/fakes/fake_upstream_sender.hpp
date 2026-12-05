#pragma once

#include <string>
#include <string_view>
#include <utility>

#include "adapters/spotify/upstream_sender.hpp"
#include "mongoose.h"

namespace picoloco::tests {

// An HTTP response as Mongoose parses it off the wire: the status line, any
// `headers` (each ending in "\r\n"), a Content-Length and the body.
class HttpResponse {
 public:
  HttpResponse(int status, std::string_view body, std::string_view headers = {})
      : text_("HTTP/1.1 " + std::to_string(status) + " Reason\r\n" + std::string(headers) +
              "Content-Length: " + std::to_string(body.size()) + "\r\n\r\n" + std::string(body)) {
    parsed_ = mg_http_parse(text_.data(), text_.size(), &message_) > 0;
  }
  // The message points into text_.
  HttpResponse(const HttpResponse&) = delete;
  HttpResponse& operator=(const HttpResponse&) = delete;

  bool parsed() const { return parsed_; }
  const mg_http_message& message() const { return message_; }

 private:
  std::string text_;
  mg_http_message message_{};
  bool parsed_ = false;
};

// Records each send() and answers it with `result`. The listener of an
// accepted request waits for the test to deliver its one callback.
class FakeUpstreamSender final : public adapters::spotify::UpstreamSender {
 public:
  SendResult send(Host host, std::string_view method, std::string_view target,
                  std::string_view headers, std::string_view body, Listener& listener) override {
    ++sends;
    last_host = host;
    last_method = method;
    last_target = target;
    // Copied, as the real sender does.
    last_headers = headers;
    last_body = body;
    last_headers_view = headers;
    last_body_view = body;
    if (result == SendResult::kAccepted) {
      pending_ = &listener;
    }
    return result;
  }

  bool awaiting_callback() const { return pending_ != nullptr; }

  // Delivers the accepted request's response.
  void respond(int status, std::string_view body, std::string_view headers = {}) {
    const HttpResponse response(status, body, headers);
    if (response.parsed() && pending_ != nullptr) {
      std::exchange(pending_, nullptr)->on_response(response.message());
    }
  }

  // Ends the accepted request without a response.
  void fail(Failure failure) {
    if (pending_ != nullptr) {
      std::exchange(pending_, nullptr)->on_failure(failure);
    }
  }

  SendResult result = SendResult::kAccepted;
  int sends = 0;
  Host last_host = Host::kApi;
  std::string last_method;
  std::string last_target;
  std::string last_headers;
  std::string last_body;
  // The caller's own buffers, to check what they hold once send() has
  // returned.
  std::string_view last_headers_view;
  std::string_view last_body_view;

 private:
  Listener* pending_ = nullptr;
};

}  // namespace picoloco::tests
