#pragma once

/**
 * A minimal HTTP/1.1 server, on 127.0.0.1 only: one request per
 * connection (Connection: close) and a handler that answers each
 * request. Nothing here knows the engine. Two users: the headless engine
 * server (src/headless), whose responses are open to ANY origin (the
 * test runners load the page from elsewhere), and the app's browser UI
 * (src/browser_ui.h), whose responses are same-origin only.
 */

#include <juce_core/juce_core.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace celestrian::http {

struct Request {
  juce::String method;
  juce::String path;                             // without its query string
  std::map<juce::String, juce::String> headers;  // names in lower case
  juce::String body;
};

struct Response {
  int status = 200;
  juce::String mime = "text/plain";
  juce::MemoryBlock body;
};

/** An empty response with `status`. */
inline Response statusOnly(int status) { return {status, "text/plain", {}}; }

/** 200 with `value` as JSON. */
inline Response json(const juce::var& value) {
  const auto text = juce::JSON::toString(value, true).toStdString();
  return {200, "application/json", juce::MemoryBlock(text.data(), text.size())};
}

inline constexpr int kSocketTimeoutMs = 5000;

/** Reads one request: the head, then `Content-Length` bytes of body.
 * False when the peer sends nothing in time (a browser's speculative
 * connection) or the head is not a request line. */
inline bool readRequest(juce::StreamingSocket& socket, Request& request) {
  static constexpr const char* kHeadEnd = "\r\n\r\n";
  static constexpr size_t kHeadEndLength = 4;
  static constexpr size_t kMaxHeadBytes = 64 * 1024;
  static constexpr int64_t kMaxBodyBytes = 64 * 1024 * 1024;
  std::vector<char> data;
  size_t head_end = std::string::npos;
  int64_t content_length = 0;
  char chunk[8192];
  while (head_end == std::string::npos ||
         (int64_t)(data.size() - head_end - kHeadEndLength) < content_length) {
    if (socket.waitUntilReady(true, kSocketTimeoutMs) <= 0) return false;
    const int count = socket.read(chunk, (int)sizeof(chunk), false);
    if (count <= 0) return false;
    data.insert(data.end(), chunk, chunk + count);
    if (head_end != std::string::npos) {
      if ((int64_t)(data.size() - head_end - kHeadEndLength) > kMaxBodyBytes)
        return false;
      continue;
    }
    if (data.size() > kMaxHeadBytes) return false;
    const std::string text(data.data(), data.size());
    head_end = text.find(kHeadEnd);
    if (head_end == std::string::npos) continue;
    juce::StringArray lines;
    lines.addLines(juce::String(text.substr(0, head_end)));
    if (lines.isEmpty()) return false;
    juce::StringArray request_line;
    request_line.addTokens(lines[0], " ", "");
    if (request_line.size() < 2) return false;
    request.method = request_line[0];
    request.path = request_line[1].upToFirstOccurrenceOf("?", false, false);
    for (int i = 1; i < lines.size(); ++i) {
      request.headers[lines[i]
                          .upToFirstOccurrenceOf(":", false, false)
                          .trim()
                          .toLowerCase()] =
          lines[i].fromFirstOccurrenceOf(":", false, false).trim();
    }
    const auto length = request.headers.find("content-length");
    if (length != request.headers.end()) {
      const juce::String raw = length->second.trim();
      if (raw.isEmpty() || !raw.containsOnly("0123456789")) return false;
      content_length = raw.getLargeIntValue();
      if (content_length < 0 || content_length > kMaxBodyBytes) return false;
    }
  }
  request.body = juce::String::fromUTF8(data.data() + head_end + kHeadEndLength,
                                        (int)content_length);
  return true;
}

/** Writes every byte. One send takes only part of a large body, and a
 * body cut short reads as "Failed to fetch" in the browser. */
inline bool writeAll(juce::StreamingSocket& socket, const void* data,
                     size_t size) {
  static constexpr size_t kMaxSend = 1 << 16;
  const char* bytes = static_cast<const char*>(data);
  size_t sent = 0;
  while (sent < size) {
    if (socket.waitUntilReady(false, kSocketTimeoutMs) <= 0) return false;
    const int count =
        socket.write(bytes + sent, (int)std::min(size - sent, kMaxSend));
    if (count < 0) return false;
    sent += (size_t)count;
  }
  return true;
}

/** Who may read a response from another origin. */
enum class Origins {
  ANY,          // CORS open to every origin (the headless test server)
  SAME_ORIGIN,  // no CORS headers: a page from elsewhere reads nothing
};

inline void respond(juce::StreamingSocket& socket, const Response& response,
                    Origins origins) {
  const char* reason = response.status == 200   ? "OK"
                       : response.status == 204 ? "No Content"
                       : response.status == 403 ? "Forbidden"
                       : response.status == 404 ? "Not Found"
                                                : "Bad Request";
  juce::String head;
  head << "HTTP/1.1 " << response.status << " " << reason << "\r\n"
       << "Content-Type: " << response.mime << "\r\n"
       << "Content-Length: " << (int64_t)response.body.getSize() << "\r\n"
       << "Cache-Control: no-store\r\n";
  if (origins == Origins::ANY) {
    head << "Access-Control-Allow-Origin: *\r\n"
         << "Access-Control-Allow-Headers: Content-Type\r\n";
  }
  head << "Connection: close\r\n\r\n";
  const auto head_bytes = head.toStdString();
  if (!writeAll(socket, head_bytes.data(), head_bytes.size())) return;
  if (response.body.getSize() > 0)
    writeAll(socket, response.body.getData(), response.body.getSize());
}

/** Accepts on 127.0.0.1:`port` (0: a free port the system picks; see
 * port()) and answers each request with `handler(request)`. With
 * Origins::ANY a CORS preflight (OPTIONS) is answered here; with
 * SAME_ORIGIN it is refused, so a cross-origin page cannot send a
 * request that carries a custom header.
 * ONE THREAD PER CONNECTION: a slow request (a long render) and a
 * connection the browser opens and never writes to must not stall the
 * others — so `handler` is called from many threads at once. */
class Server : public juce::Thread {
 public:
  using Handler = std::function<Response(const Request&)>;

  Server(int port, Handler handler, Origins origins = Origins::ANY)
      : juce::Thread("engine http"),
        port_(port),
        handler_(std::move(handler)),
        origins_(origins) {}

  /** False when the port cannot be bound. */
  bool listen() { return listener_.createListener(port_, "127.0.0.1"); }

  /** The port bound by listen(): the one asked for, or the system's
   * pick when that was 0. */
  int port() const { return listener_.getBoundPort(); }

  void stopListening() { listener_.close(); }

  void run() override {
    while (!threadShouldExit()) {
      std::shared_ptr<juce::StreamingSocket> connection(
          listener_.waitForNextConnection());
      if (connection == nullptr) continue;
      // Capture handler and origins by value: detached connection threads may
      // outlive Server destruction (e.g. a slow read or open dialog).
      juce::Thread::launch(
          [connection, handler = handler_, origins = origins_] {
            Request request;
            if (readRequest(*connection, request)) {
              const bool preflight = request.method == "OPTIONS";
              respond(*connection,
                      !preflight                 ? handler(request)
                      : origins == Origins::ANY ? statusOnly(204)
                                                : statusOnly(403),
                      origins);
            }
            connection->close();
          });
    }
  }

 private:
  const int port_;
  const Handler handler_;
  const Origins origins_;
  juce::StreamingSocket listener_;
};

}  // namespace celestrian::http
