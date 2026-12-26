/**
 * The browser UI's server (src/browser_ui.h): it answers this app's own
 * page and nobody else. Every request must name 127.0.0.1 or localhost
 * on the bound port; a bridge call must also carry the launch token;
 * a cross-origin preflight is refused and no response carries CORS
 * headers (src/http_server.h, Origins::SAME_ORIGIN).
 */

#include <juce_core/juce_core.h>

#include "../src/browser_ui.h"
#include "../src/http_server.h"
#include "test_utils.h"

namespace celestrian {

namespace {

using Args = juce::Array<juce::var>;

http::Request request(const juce::String& method, const juce::String& path,
                      const juce::String& host) {
  http::Request r;
  r.method = method;
  r.path = path;
  r.headers["host"] = host;
  return r;
}

http::Request call(const juce::String& name, const juce::String& host,
                   const juce::String& token) {
  auto r = request("POST", "/call", host);
  if (token.isNotEmpty()) r.headers["x-celestrian-token"] = token;
  r.body = "{\"name\": \"" + name + "\", \"args\": [2, 3]}";
  return r;
}

juce::String bodyOf(const http::Response& r) {
  return juce::String::fromUTF8((const char*)r.body.getData(),
                                (int)r.body.getSize());
}

/** One raw request over a socket; answers the whole response text. */
juce::String exchange(int port, const juce::String& text) {
  juce::StreamingSocket s;
  if (!s.connect("127.0.0.1", port, 2000)) return {};
  const auto bytes = text.toStdString();
  s.write(bytes.data(), (int)bytes.size());
  juce::MemoryOutputStream got;
  char buf[4096];
  while (s.waitUntilReady(true, 2000) > 0) {
    const int n = s.read(buf, sizeof(buf), false);
    if (n <= 0) break;
    got.write(buf, (size_t)n);
  }
  return got.toString();
}

}  // namespace

class BrowserUiTests : public juce::UnitTest {
 public:
  BrowserUiTests() : juce::UnitTest("Browser UI server (ui.md Browser UI)") {}

  void runTest() override {
    const juce::File ui = test_utils::freshTempDir("browser_ui_tests");
    ui.getChildFile("index.html").replaceWithText("<!doctype html>hi");

    BrowserUi::Methods methods;
    methods["add"] = [](const Args& a, bridge::Completion done) {
      done((int)a[0] + (int)a[1]);
    };
    BrowserUi browser(methods, ui, [] {});
    // Never started: no port is bound, so the host it answers is :0.
    const juce::String host = "127.0.0.1:0";
    const juce::String token = browser.token();

    beginTest("The token is long and random per launch");
    {
      BrowserUi other(methods, ui, [] {});
      expectEquals(token.length(), 32);
      expect(token != other.token());
    }

    beginTest("The page and its files are served to the right host");
    {
      ui.getChildFile("a..b.js").replaceWithText("ok");
      const auto r = browser.route(request("GET", "/", host));
      expectEquals(r.status, 200);
      expect(bodyOf(r).contains("hi"));
      expectEquals(
          browser.route(request("GET", "/index.html", "localhost:0")).status,
          200);
      expectEquals(browser.route(request("GET", "/a..b.js", host)).status, 200);
      expectEquals(browser.route(request("GET", "/missing.js", host)).status,
                   404);
      expectEquals(browser.route(request("GET", "/../secret", host)).status,
                   404);
      expectEquals(browser.route(request("GET", "//etc/hosts", host)).status,
                   404);
      expectEquals(browser.route(request("GET", "/~/secret", host)).status,
                   404);

#if JUCE_LINUX || JUCE_MAC
      // A symlinked ui/ directory still serves its files.
      const juce::File link =
          ui.getParentDirectory().getChildFile("browser_ui_tests_link");
      link.deleteRecursively();
      expect(ui.createSymbolicLink(link, true));
      BrowserUi linked(methods, link, [] {});
      expectEquals(linked.route(request("GET", "/index.html", host)).status,
                   200);
      link.deleteFile();
#endif
    }

    beginTest("Any other host is refused, page and calls alike");
    {
      expectEquals(browser.route(request("GET", "/", "evil.example:0")).status,
                   403);
      expectEquals(browser.route(request("GET", "/", "127.0.0.1:1234")).status,
                   403);
      expectEquals(browser.route(call("add", "evil.example:0", token)).status,
                   403);
      auto no_host = request("GET", "/", host);
      no_host.headers.erase("host");
      expectEquals(browser.route(no_host).status, 403);
    }

    beginTest("A call needs the launch token");
    {
      expectEquals(browser.route(call("add", host, "")).status, 403);
      expectEquals(browser.route(call("add", host, "0123")).status, 403);
      const auto r = browser.route(call("add", host, token));
      expectEquals(r.status, 200);
      expectEquals((int)juce::JSON::parse(bodyOf(r)).getProperty("result", 0),
                   5);
    }

    beginTest("An unknown method is 404");
    expectEquals(browser.route(call("nope", host, token)).status, 404);

    beginTest("Same-origin server: preflight refused, no CORS headers");
    {
      http::Server server(
          0, [](const http::Request&) { return http::statusOnly(200); },
          http::Origins::SAME_ORIGIN);
      expect(server.listen());
      server.startThread();
      const int port = server.port();
      expect(port > 0);
      const auto pre = exchange(port,
                                "OPTIONS /call HTTP/1.1\r\nHost: 127.0.0.1\r\n"
                                "Origin: https://evil.example\r\n\r\n");
      expect(pre.startsWith("HTTP/1.1 403"), pre);
      const auto get =
          exchange(port, "GET / HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");
      expect(get.startsWith("HTTP/1.1 200"), get);
      expect(!get.containsIgnoreCase("access-control"), get);
      server.stopListening();
      server.stopThread(2000);
    }

    beginTest("The headless server's policy still opens every origin");
    {
      http::Server server(
          0, [](const http::Request&) { return http::statusOnly(200); },
          http::Origins::ANY);
      expect(server.listen());
      server.startThread();
      const auto pre =
          exchange(server.port(), "OPTIONS /call HTTP/1.1\r\nHost: x\r\n\r\n");
      expect(pre.startsWith("HTTP/1.1 204"), pre);
      expect(pre.contains("Access-Control-Allow-Origin: *"), pre);
      server.stopListening();
      server.stopThread(2000);
    }

    beginTest(
        "Negative Content-Length is rejected and in-flight requests survive "
        "Server destruction");
    {
      juce::WaitableEvent entered;
      juce::WaitableEvent release;
      juce::WaitableEvent done;
      int port = 0;
      {
        http::Server server(
            0,
            [&](const http::Request&) {
              entered.signal();
              release.wait(2000);
              return http::statusOnly(200);
            },
            http::Origins::SAME_ORIGIN);
        expect(server.listen());
        server.startThread();
        port = server.port();

        // Negative Content-Length closes without a 200.
        const auto bad = exchange(port,
                                  "POST /call HTTP/1.1\r\nHost: "
                                  "127.0.0.1\r\nContent-Length: -5\r\n\r\n");
        expect(bad.isEmpty(), bad);

        // Start a request that stays in flight past server destruction.
        juce::Thread::launch([port, &done] {
          exchange(port, "GET / HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");
          done.signal();
        });
        expect(entered.wait(2000));
        server.stopListening();
        server.stopThread(2000);
      }  // server destroyed while the handler is still running
      release.signal();
      expect(done.wait(2000));
    }
  }
};

static BrowserUiTests browserUiTests;

}  // namespace celestrian
