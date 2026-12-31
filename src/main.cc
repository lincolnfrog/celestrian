#include <juce_gui_basics/juce_gui_basics.h>

#include "main_component.h"
#include "plugin_scan_worker.h"

class CelestrianApplication : public juce::JUCEApplication {
 public:
  CelestrianApplication() {}

  const juce::String getApplicationName() override { return "Celestrian"; }
  const juce::String getApplicationVersion() override {
    return CELESTRIAN_VERSION;  // CMakeLists.txt, project()
  }
  // MUST stay true: the plugin scan re-launches this executable as its
  // worker. Under single-instance enforcement JUCE would hand the
  // worker's command line to the running app and the child would exit
  // without scanning.
  bool moreThanOneInstanceAllowed() override { return true; }

  void initialise(const juce::String& commandLine) override {
    // Scan worker mode (src/plugin_scan_worker.h): no window, no dock
    // icon, and no logger — it would wipe the running app's log.
    const auto args = getCommandLineParameterArray();
    if (celestrian::scan_worker::isWorkerInvocation(args)) {
#if JUCE_MAC
      juce::Process::setDockIconVisible(false);  // no bouncing icon per worker
#endif
      setApplicationReturnValue(celestrian::scan_worker::run(args));
      quit();
      return;
    }

    // Write the per-run log into a writable app-data directory rather than
    // CWD, which is read-only when launched from Finder or Start Menu.
    auto logDir =
        juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
            .getChildFile("Celestrian")
            .getChildFile("Logs");
    logDir.createDirectory();
    auto logFile = logDir.getChildFile("celestrian_debug.log");
    logFile.deleteFile();  // Wipe previous run's logs
    fileLogger.reset(new juce::FileLogger(logFile, "Celestrian Debug Log"));
    juce::Logger::setCurrentLogger(fileLogger.get());
    juce::Logger::writeToLog(getApplicationName() + " " +
                             getApplicationVersion());

    mainWindow.reset(new MainWindow(getApplicationName()));
  }

  void shutdown() override {
    // Destroy the window (and AudioEngine / RtLog drain) BEFORE detaching the
    // file logger so shutdown diagnostics are captured on disk.
    mainWindow.reset();
    juce::Logger::setCurrentLogger(nullptr);
    fileLogger.reset();
  }

  void systemRequestedQuit() override { quit(); }

  void anotherInstanceStarted(const juce::String& commandLine) override {}

  class MainWindow : public juce::DocumentWindow {
   public:
    MainWindow(juce::String name)
        : DocumentWindow(
              name,
              juce::Desktop::getInstance().getDefaultLookAndFeel().findColour(
                  juce::ResizableWindow::backgroundColourId),
              DocumentWindow::allButtons) {
      setUsingNativeTitleBar(true);
      auto* main = new MainComponent();
      setContentOwned(main, true);

#if JUCE_IOS || JUCE_ANDROID
      setFullScreen(true);
#else
      setResizable(true, true);
      centreWithSize(getWidth(), getHeight());
#endif

      // The browser UI is a window of its own (src/browser_ui.h); this
      // one, with nothing in it, stays hidden.
      setVisible(!main->usesBrowserUi());
    }

    void closeButtonPressed() override {
      JUCEApplication::getInstance()->systemRequestedQuit();
    }

    // Coming back to the app (alt-tab, a taskbar click) must bring the
    // keyboard back to the page — Space, R, +/− live there. Deferred:
    // JUCE restores its own focus record during the activation itself,
    // and the hand-off must land after it.
    void activeWindowStatusChanged() override {
      DocumentWindow::activeWindowStatusChanged();
      if (!isActiveWindow()) return;
      juce::Component::SafePointer<MainComponent> main(
          dynamic_cast<MainComponent*>(getContentComponent()));
      juce::MessageManager::callAsync([main] {
        if (main != nullptr) main->focusWebView();
      });
    }

   private:
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(MainWindow)
  };

 private:
  std::unique_ptr<MainWindow> mainWindow;
  std::unique_ptr<juce::FileLogger> fileLogger;
};

START_JUCE_APPLICATION(CelestrianApplication)
