/**
 * Copyright 2024 ZQH
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 * http://www.apache.org/licenses/LICENSE-2.0
 */

#ifndef __BLOCKING_QUEUE_H__
#define __BLOCKING_QUEUE_H__

#include <stddef.h>

// Work item for the blocking thread pool: func runs in worker thread,
// onComplete runs after func finishes (posts to CoroCompletionHub).
struct WorkItem {
  void (*func)(void *ctx);
  void *ctx;
  void (*onComplete)(void *ctx);
};

#ifdef __cplusplus

#include <condition_variable>
#include <mutex>
#include <queue>
#include <thread>
#include <vector>

class BlockingWorkQueue {
 public:
  static BlockingWorkQueue &Instance();

  void Submit(WorkItem item);

  // Native wait-point hooks for the saturation fallback: when the queue is
  // full, Submit runs the work item INLINE on the submitting executor
  // thread - the item blocking syscall then stalls the executor outside
  // any safepoint accounting. Each module LangModuleInit registers its
  // api BeginNativeWait/EndNativeWait here together with the api pointer
  // (captureless thunks - a plain function pointer cannot carry state);
  // the executor membership test inside the VM primitives makes this a
  // no-op on the worker threads, so the regular dequeue path needs no
  // bracketing. Unset hooks (module unit tests, pre-init submits) leave
  // the inline run unwrapped.
  void SetWaitPointHooks(void (*begin)(void *), void (*end)(void *), void *ctx);

 private:
  BlockingWorkQueue();
  ~BlockingWorkQueue() = delete;

  void WorkerLoop();
  void WorkerLoopBody();

  std::vector<std::thread> workers_;
  std::queue<WorkItem> queue_;
  std::mutex mutex_;
  std::condition_variable cv_;
  void (*waitBegin_)(void *) = nullptr;
  void (*waitEnd_)(void *) = nullptr;
  void *waitCtx_ = nullptr;
};

#endif  // __cplusplus

#endif  // __BLOCKING_QUEUE_H__
