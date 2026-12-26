#include "browser_ui.h"

#include <juce_core/juce_core.h>

#include <atomic>
#include <random>
#include <utility>

#include "bridge_call.h"

#if JUCE_LINUX || JUCE_MAC
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
#endif

namespace celestrian {

namespace {

// How long an HTTP thread waits for a call's completion. Generous: a
// chooser verb answers only when the user closes its dialog.
constexpr int kCallTimeoutMs = 10 * 60 * 1000;
// The page polls every 50 ms (ui/js/app.js POLL_MS) and the browser is
// told never to throttle it, so this much silence means no page. Cold
// starts and existing-profile handoffs get a longer initial grace before
// the first request arrives.
constexpr juce::int64 kSilentMs = 5000;
constexpr juce::int64 kStartGraceMs = 30000;

juce::int64 nowMs() { return juce::Time::currentTimeMillis(); }

juce::String randomToken() {
  std::random_device rd;
  juce::String t;
  for (int i = 0; i < 4; ++i)
    t << juce::String::toHexString((juce::int64)rd()).paddedLeft('0', 8);
  return t;
}

}  // namespace

// The router's state, shared with every connection thread: a request in
// flight when the BrowserUi goes away still finds it, and `alive` (read
// and cleared on the message thread only) keeps any late call from
// reaching the engine.
struct BrowserUiState {
  BrowserUi::Methods methods;
  juce::File ui_dir;
  juce::String token;
  std::atomic<int> port{0};
  std::atomic<juce::int64> last_request_ms{0};
  std::atomic<bool> ever_connected{false};
  bool alive = true;  // message thread only
};

namespace {

http::Response routeWith(const std::shared_ptr<BrowserUiState>& state,
                         const http::Request& request) {
  const juce::String port(state->port.load());
  const auto host = request.headers.find("host");
  if (host == request.headers.end() || (host->second != "127.0.0.1:" + port &&
                                        host->second != "localhost:" + port))
    return http::statusOnly(403);
  state->last_request_ms.store(nowMs());
  state->ever_connected.store(true);

  if (request.method == "POST" && request.path == "/call") {
    const auto token = request.headers.find("x-celestrian-token");
    if (token == request.headers.end() || token->second != state->token)
      return http::statusOnly(403);
    const juce::var body = juce::JSON::parse(request.body);
    const juce::String name = body.getProperty("name", "").toString();
    juce::Array<juce::var> args;
    if (auto* a = body.getProperty("args", juce::var()).getArray()) args = *a;
    const auto it = state->methods.find(name);
    if (it == state->methods.end()) {
      juce::Logger::writeToLog("BrowserUi: unknown bridge method " + name);
      return http::statusOnly(404);
    }
    // Checked where the handler runs, on the message thread.
    bridge::Handler guarded = [state, handler = it->second](
                                  const juce::Array<juce::var>& a,
                                  bridge::Completion done) {
      if (!state->alive) {
        done(juce::var());
        return;
      }
      handler(a, std::move(done));
    };
    const auto result = bridge::callAndWait(std::move(guarded), std::move(args),
                                            kCallTimeoutMs);
    if (!result)
      juce::Logger::writeToLog("BrowserUi: " + name + " never completed");
    auto* o = new juce::DynamicObject();
    o->setProperty("result", result ? *result : juce::var());
    return http::json(juce::var(o));
  }

  if (request.method == "GET") {
    juce::String rel = request.path;
    if (rel.startsWith("/")) rel = rel.substring(1);
    if (rel.isEmpty()) rel = "index.html";
    const juce::File file = state->ui_dir.getChildFile(rel);
    if (!file.isAChildOf(state->ui_dir)) return http::statusOnly(404);
    if (file.isSymbolicLink()) {
      const juce::File target = file.getLinkedTarget();
      if (!target.isAChildOf(state->ui_dir) &&
          !target.isAChildOf(state->ui_dir.getLinkedTarget()))
        return http::statusOnly(404);
    }
    http::Response response{200, bridge::mimeFor(file), {}};
    if (!file.existsAsFile() || !file.loadFileAsData(response.body))
      return http::statusOnly(404);
    return response;
  }
  return http::statusOnly(400);
}

}  // namespace

BrowserUi::BrowserUi(Methods methods, juce::File ui_dir,
                     std::function<void()> on_closed)
    : on_closed_(std::move(on_closed)),
      token_(randomToken()),
      state_(std::make_shared<BrowserUiState>()) {
  state_->methods = std::move(methods);
  state_->ui_dir = std::move(ui_dir);
  state_->token = token_;
}

BrowserUi::~BrowserUi() {
  stopTimer();
  state_->alive = false;
  stopBrowser();
  if (server_) {
    server_->stopListening();
    server_->stopThread(2000);
  }
}

juce::String BrowserUi::findBrowser() {
  const juce::String chosen =
      juce::SystemStats::getEnvironmentVariable("CELESTRIAN_BROWSER", "");
  if (chosen.isNotEmpty()) return chosen;
#if JUCE_LINUX || JUCE_MAC
  juce::StringArray dirs;
  dirs.addTokens(juce::SystemStats::getEnvironmentVariable("PATH", ""), ":",
                 "");
  for (const char* name :
       {"google-chrome-stable", "google-chrome", "chromium-browser", "chromium",
        "brave-browser", "microsoft-edge-stable", "microsoft-edge"}) {
    for (const auto& dir : dirs) {
      const juce::File f = juce::File(dir).getChildFile(name);
      if (dir.isNotEmpty() && f.existsAsFile() &&
          access(f.getFullPathName().toRawUTF8(), X_OK) == 0)
        return f.getFullPathName();
    }
  }
#endif
  return {};
}

bool BrowserUi::start(const juce::String& query) {
#if JUCE_LINUX || JUCE_MAC
  browser_ = findBrowser();
  if (browser_.isEmpty()) {
    juce::Logger::writeToLog("BrowserUi: no Chromium-family browser found");
    return false;
  }
  server_ = std::make_unique<http::Server>(
      0,
      [state = state_](const http::Request& r) { return routeWith(state, r); },
      http::Origins::SAME_ORIGIN);
  if (!server_->listen()) {
    juce::Logger::writeToLog("BrowserUi: cannot listen on 127.0.0.1");
    server_.reset();
    return false;
  }
  state_->port.store(server_->port());
  server_->startThread();
  url_ = "http://127.0.0.1:" + juce::String(server_->port()) +
         "/index.html?bridge=http&token=" + token_ + query;
  if (!launch()) {
    server_->stopListening();
    server_->stopThread(2000);
    server_.reset();
    return false;
  }
  startTimer(1000);
  return true;
#else
  juce::ignoreUnused(query);
  return false;
#endif
}

bool BrowserUi::reopen() {
  if (launch()) {
    closed_reported_ = false;
    return true;
  }
  juce::Logger::writeToLog("BrowserUi: reopen failed");
  return false;
}

http::Response BrowserUi::route(const http::Request& request) {
  if (server_) state_->port.store(server_->port());
  return routeWith(state_, request);
}

bool BrowserUi::launch() {
#if JUCE_LINUX || JUCE_MAC
  const juce::File profile =
      juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
          .getChildFile("Celestrian")
          .getChildFile("browser-ui");
  profile.createDirectory();
  const juce::StringArray args{
      browser_,
      "--app=" + url_,
      "--user-data-dir=" + profile.getFullPathName(),
      "--class=Celestrian",
      "--start-maximized",
      "--no-first-run",
      "--no-default-browser-check",
      // The page is the UI: it keeps polling when hidden or covered.
      "--disable-background-timer-throttling",
      "--disable-renderer-backgrounding",
      "--disable-backgrounding-occluded-windows",
  };
  std::vector<std::string> storage;
  for (const auto& a : args) storage.push_back(a.toStdString());
  std::vector<char*> argv;
  for (auto& s : storage) argv.push_back(s.data());
  argv.push_back(nullptr);

  posix_spawn_file_actions_t actions;
  posix_spawn_file_actions_init(&actions);
  // The browser's own chatter stays out of the app's terminal.
  posix_spawn_file_actions_addopen(&actions, 1, "/dev/null", O_WRONLY, 0);
  posix_spawn_file_actions_addopen(&actions, 2, "/dev/null", O_WRONLY, 0);
  pid_t pid = -1;
  const int rc =
      posix_spawn(&pid, argv[0], &actions, nullptr, argv.data(), environ);
  posix_spawn_file_actions_destroy(&actions);
  if (rc != 0) {
    juce::Logger::writeToLog("BrowserUi: cannot launch " + browser_);
    return false;
  }
  pid_ = pid;
  state_->ever_connected.store(false);
  state_->last_request_ms.store(nowMs());
  juce::Logger::writeToLog("BrowserUi: " + browser_ +
                           " on 127.0.0.1:" + juce::String(server_->port()));
  return true;
#else
  return false;
#endif
}

bool BrowserUi::browserRunning() {
#if JUCE_LINUX || JUCE_MAC
  if (pid_ <= 0) return false;
  int status = 0;
  if (waitpid(pid_, &status, WNOHANG) == 0) return true;
  pid_ = -1;
#endif
  return false;
}

void BrowserUi::stopBrowser() {
#if JUCE_LINUX || JUCE_MAC
  if (pid_ <= 0) return;
  kill(pid_, SIGTERM);
  for (int i = 0; i < 40; ++i) {
    int status = 0;
    if (waitpid(pid_, &status, WNOHANG) != 0) {
      pid_ = -1;
      return;
    }
    juce::Thread::sleep(50);
  }
  kill(pid_, SIGKILL);
  int status = 0;
  waitpid(pid_, &status, 0);
  pid_ = -1;
#endif
}

void BrowserUi::timerCallback() {
  if (closed_reported_) return;
  if (browserRunning()) return;
  const juce::int64 grace =
      state_->ever_connected.load() ? kSilentMs : kStartGraceMs;
  if (nowMs() - state_->last_request_ms.load() < grace) return;
  closed_reported_ = true;
  juce::Logger::writeToLog("BrowserUi: the window is closed");
  if (on_closed_) on_closed_();
}

}  // namespace celestrian
