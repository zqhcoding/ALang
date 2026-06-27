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

  // Wait for all submitted work to complete (for shutdown)
  void Shutdown();

 private:
  BlockingWorkQueue();
  ~BlockingWorkQueue();

  void WorkerLoop();

  std::vector<std::thread> workers_;
  std::queue<WorkItem> queue_;
  std::mutex mutex_;
  std::condition_variable cv_;
  bool shutdown_{false};
};

#endif  // __cplusplus

#endif  // __BLOCKING_QUEUE_H__
