#pragma once

/**
 * THE BROWSER UI (docs/ui.md "Browser UI"): the app's page shown in a
 * Chromium-family browser's app window instead of the embedded
 * WebBrowserComponent. The bridge table goes over HTTP on loopback, the
 * very wire the headless engine server speaks (POST /call {name, args}
 * → {result}; ui/js/bridge_http.js), and ui/ is served from the same
 * origin.
 *
 * Why: on Linux the embedded view is WebKitGTK, run in a child process
 * and reparented through Xwayland. There, HTML drag-and-drop never
 * drops, pointer captures go missing, the page pins a core, and the
 * child crashes on quit. Chromium is the engine the Windows build
 * (WebView2) already runs.
 *
 * Locked to this app's page alone:
 *   - it listens on 127.0.0.1 only, on a port the system picks;
 *   - every request must name that host and port in its Host header (no
 *     DNS-rebound name reaches it);
 *   - POST /call must carry the launch's random token in
 *     X-Celestrian-Token, and the response has no CORS headers. A page
 *     from any other origin cannot add that header without a preflight,
 *     and the preflight is refused.
 *
 * The browser runs on its own profile (~/.config/Celestrian/browser-ui),
 * so its window is the app's and nobody else's. CLOSING it is closing the
 * app: once the browser process has exited AND the page has stopped
 * polling, `on_closed` is called. Both are required, because a browser
 * already running on that profile takes the window over and the process
 * launched here exits at once.
 */

#include <juce_events/juce_events.h>

#include <functional>
#include <map>
#include <memory>

#include "bridge_dispatch.h"
#include "http_server.h"

namespace celestrian {

struct BrowserUiState;

class BrowserUi : private juce::Timer {
 public:
  using Methods = std::map<juce::String, bridge::Handler>;

  /** `ui_dir` holds index.html. `on_closed` runs on the message thread
   * when the window is gone (see the header comment). */
  BrowserUi(Methods methods, juce::File ui_dir,
            std::function<void()> on_closed);
  ~BrowserUi() override;

  /** The browser to launch: $CELESTRIAN_BROWSER when set, else the
   * first Chromium-family browser on PATH. Empty when there is none. */
  static juce::String findBrowser();

  /** Listens, then opens the page (`query` is appended to its URL, e.g.
   * "&debug=true"). False, with nothing left running, when there is no
   * browser or the port cannot be bound: the caller falls back to the
   * embedded view. */
  bool start(const juce::String& query);

  /** Opens the page again (the window was closed during a take). False
   * when launching the browser fails. */
  bool reopen();

  /** The request router, public for the tests. */
  http::Response route(const http::Request& request);

  int port() const { return server_ ? server_->port() : 0; }
  const juce::String& token() const { return token_; }

 private:
  void timerCallback() override;
  bool launch();
  bool browserRunning();
  void stopBrowser();

  const std::function<void()> on_closed_;
  const juce::String token_;
  // What the connection threads read: shared, so one still in flight
  // when this goes away finds it (browser_ui.cc).
  const std::shared_ptr<BrowserUiState> state_;
  juce::String browser_;
  juce::String url_;
  std::unique_ptr<http::Server> server_;
  int pid_ = -1;
  bool closed_reported_ = false;
};

}  // namespace celestrian
