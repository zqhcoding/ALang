/**
 * Copyright 2024 ZQH
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 * http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

// Workspace file watcher (docs/design/als.md decision 7): a background
// thread per platform backend -- FSEvents (macOS), inotify (Linux),
// ReadDirectoryChangesW (Windows) -- posts changed .al paths into a
// coalesced set; the server main loop drains between requests and
// rebuilds the workspace index debounced. The watcher only ever posts
// paths: no parsing or index work happens off the main thread.

#ifndef __LSP_WATCHER_H__
#define __LSP_WATCHER_H__

#include <set>
#include <string>

namespace lang {
namespace lsp {

class WorkspaceWatcher {
 public:
  WorkspaceWatcher();
  ~WorkspaceWatcher();

  WorkspaceWatcher(const WorkspaceWatcher &) = delete;
  WorkspaceWatcher &operator=(const WorkspaceWatcher &) = delete;

  // Begin watching `root` recursively. Calling Start again on a running
  // watcher restarts it against the new root.
  void Start(const std::string &root);

  // Stop the backend thread and join it (safe on a never-started or
  // already-stopped watcher).
  void Stop();

  // Take the coalesced changed paths (each path appears once; repeated
  // changes collapse). Returns false when nothing changed.
  bool Drain(std::set<std::string> *out);

  bool Running() const;

  struct Impl;

 private:
  Impl *impl_;
};

}  // namespace lsp
}  // namespace lang

#endif  // __LSP_WATCHER_H__
