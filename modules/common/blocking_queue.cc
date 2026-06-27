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

BlockingWorkQueue &BlockingWorkQueue::Instance() {
  static BlockingWorkQueue instance;
  return instance;
}

BlockingWorkQueue::BlockingWorkQueue() {
  for (int i = 0; i < kWorkerCount; ++i) {
    workers_.emplace_back(&BlockingWorkQueue::WorkerLoop, this);
  }
}

BlockingWorkQueue::~BlockingWorkQueue() {
  Shutdown();
}

void BlockingWorkQueue::WorkerLoop() {
  while (true) {
    WorkItem item;
    {
      std::unique_lock<std::mutex> lock(mutex_);
      cv_.wait(lock, [this] { return !queue_.empty() || shutdown_; });
      if (shutdown_ && queue_.empty()) {
        return;
      }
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

void BlockingWorkQueue::Shutdown() {
  {
    std::unique_lock<std::mutex> lock(mutex_);
    if (shutdown_) {
      return;
    }
    shutdown_ = true;
  }
  cv_.notify_all();
  for (auto &worker : workers_) {
    if (worker.joinable()) {
      worker.join();
    }
  }
  workers_.clear();
}
