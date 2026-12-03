/**
 * Copyright 2024 ZQH
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 * http://www.apache.org/licenses/LICENSE-2.0
 */

#include "blocking_queue.h"

#include "coro_completion.h"

#include <cstdlib>
#include <cstdio>

// Worker count: AL_BLOCKING_QUEUE_WORKERS (default 4, min 1). The queue is bounded
// (kMaxQueued); an overflowing Submit logs a warning and runs the work item
// inline on the submitting (VM) thread - the work still happens, with a
// backpressure signal, and inline execution must not Submit again.
static const size_t kMaxQueued = 1024;

static int WorkerCountFromEnv() {
  const char *env = std::getenv("AL_BLOCKING_QUEUE_WORKERS");
  if (env == nullptr) {
    return 4;
  }
  const int n = std::atoi(env);
  if (n < 1) {
    return 1;
  }
  if (n > 64) {
    return 64;
  }
  return n;
}

// The queue is a process-lifetime singleton, intentionally leaked (never
// destroyed). Worker threads may be blocked forever inside user I/O (e.g.
// fopen on a FIFO whose writer never comes) with no way to wake or join
// them; destroying the queue at static-destruction time (dlclose / exit
// teardown) would hang the process on every exit that leaves a coroutine
// parked in a background read. The heap object stays valid for the workers'
// whole life; the OS reclaims the threads and the object at process exit.
BlockingWorkQueue &BlockingWorkQueue::Instance() {
  static BlockingWorkQueue *instance = new BlockingWorkQueue();
  return *instance;
}

BlockingWorkQueue::BlockingWorkQueue() {
  const int n = WorkerCountFromEnv();
  for (int i = 0; i < n; ++i) {
    workers_.emplace_back(&BlockingWorkQueue::WorkerLoop, this);
  }
}

void BlockingWorkQueue::WorkerLoop() {
  // Service thread envelope: a work item throwing a non-ALang exception has
  // no frame to surface through and would terminate the process silently -
  // report and stop hard instead.
  try {
    WorkerLoopBody();
  } catch (const std::exception &e) {
    fprintf(stderr, "[FATAL] blocking-queue worker exception: %s\n", e.what());
    std::_Exit(EXIT_FAILURE);
  } catch (...) {
    fprintf(stderr, "[FATAL] blocking-queue worker unknown exception\n");
    std::_Exit(EXIT_FAILURE);
  }
}

void BlockingWorkQueue::WorkerLoopBody() {
  while (true) {
    WorkItem item;
    {
      std::unique_lock<std::mutex> lock(mutex_);
      cv_.wait(lock, [this] { return !queue_.empty(); });
      item = queue_.front();
      queue_.pop();
    }

    // Run blocking operation in this worker thread
    if (item.func != nullptr) {
      item.func(item.ctx);
    }

    // Notify completion (onComplete posts to CoroCompletionHub)
    if (item.onComplete != nullptr) {
      item.onComplete(item.ctx);
    }

    // Pool item fully drained: release the hub's quiescent-exemption probe
    // bracket (paired with the Submit-side NotePoolWorkSubmitted).
    CoroCompletionHub::Instance().NotePoolWorkFinished();
  }
}

void BlockingWorkQueue::SetWaitPointHooks(void (*begin)(void *), void (*end)(void *), void *ctx) {
  std::lock_guard<std::mutex> lock(mutex_);
  waitBegin_ = begin;
  waitEnd_ = end;
  waitCtx_ = ctx;
}

void BlockingWorkQueue::Submit(WorkItem item) {
  void (*waitBegin)(void *) = nullptr;
  {
    std::unique_lock<std::mutex> lock(mutex_);
    if (queue_.size() >= kMaxQueued) {
      // Backpressure: run inline on the submitting thread. The item's
      // onComplete posts to the event loop, which is thread-safe.
      fprintf(stderr, "[blocking-queue] saturated (%zu queued): running work item inline\n", queue_.size());
      // The inline run below is an executor thread executing an arbitrary
      // blocking syscall - register it as quiescent so a GC round requested
      // mid-block can proceed. The hooks resolve through the calling
      // thread's executor binding, so pool worker threads dequeue
      // unregistered (no-op) even though WorkerLoop shares this path.
      waitBegin = waitBegin_;
    } else {
      queue_.push(item);
      cv_.notify_one();
      // In-flight bracket for the hub's quiescent-exemption probe: while
      // queued or executing items exist, the event loop carries an armed
      // probe timer so a coroutine parked on this item's completion is not
      // reported quiescent by the sysmon watchdog.
      CoroCompletionHub::Instance().NotePoolWorkSubmitted();
      return;
    }
  }
  if (waitBegin != nullptr) {
    waitBegin(waitCtx_);
  }
  // In-flight bracket for the hub's quiescent-exemption probe, same
  // contract as the queued path: the inline run below is an arbitrary
  // blocking syscall executing on the submitting thread, and without the
  // armed probe the sysmon watchdog's quiescent check could abort a
  // healthy VM mid-block (a saturated queue is exactly when long blocking
  // operations end up inline).
  CoroCompletionHub::Instance().NotePoolWorkSubmitted();
  if (item.func != nullptr) {
    item.func(item.ctx);
  }
  if (waitBegin != nullptr) {
    waitEnd_(waitCtx_);
  }
  if (item.onComplete != nullptr) {
    item.onComplete(item.ctx);
  }
  CoroCompletionHub::Instance().NotePoolWorkFinished();
}
