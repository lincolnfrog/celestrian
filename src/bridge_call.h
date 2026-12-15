#pragma once

/**
 * One bridge call made from a thread that is not the message thread (an
 * HTTP connection thread): the handler runs on the MESSAGE thread, as
 * every bridge verb must, and the calling thread waits for its
 * completion. A handler may complete later, from another message-thread
 * callback (a plugin still instantiating, a chooser the user has open).
 *
 * Everything the message thread touches is held by shared state, never
 * by the caller's stack: a call that starts or completes after the
 * caller gave up lands nowhere.
 */

#include <juce_events/juce_events.h>

#include <memory>
#include <optional>
#include <utility>

#include "bridge_dispatch.h"

namespace celestrian::bridge {

/** Runs `handler(args, completion)` on the message thread and answers
 * what the completion was given, or nullopt when no completion came
 * within `timeout_ms` (the call itself may still run, and finish, after
 * that). Meant for threads other than the message thread: called ON it,
 * the handler runs in place, and a completion the handler defers to a
 * later message-thread callback cannot arrive while this waits. */
inline std::optional<juce::var> callAndWait(Handler handler,
                                            juce::Array<juce::var> args,
                                            int timeout_ms) {
  struct Pending {
    juce::WaitableEvent completed;
    juce::var result;
  };
  const auto pending = std::make_shared<Pending>();
  auto run = [pending, handler = std::move(handler),
              args = std::move(args)]() {
    handler(args, [pending](juce::var r) {
      pending->result = std::move(r);
      pending->completed.signal();
    });
  };
  auto* mm = juce::MessageManager::getInstance();
  if (mm->isThisTheMessageThread())
    run();
  else
    juce::MessageManager::callAsync(std::move(run));
  if (!pending->completed.wait(timeout_ms)) return std::nullopt;
  return pending->result;
}

}  // namespace celestrian::bridge
