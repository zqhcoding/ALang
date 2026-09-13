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

static const int kWorkerCount = 4;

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
  for (int i = 0; i < kWorkerCount; ++i) {
    workers_.emplace_back(&BlockingWorkQueue::WorkerLoop, this);
  }
}

void BlockingWorkQueue::WorkerLoop() {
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
  }
}

void BlockingWorkQueue::Submit(WorkItem item) {
  {
    std::unique_lock<std::mutex> lock(mutex_);
    queue_.push(item);
  }
  cv_.notify_one();
}
