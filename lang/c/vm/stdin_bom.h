#ifndef LANG_C_VM_STDIN_BOM_H_
#define LANG_C_VM_STDIN_BOM_H_

#include <algorithm>
#include <string>

namespace lang {
namespace vm {

// Stream-head UTF-8 BOM stripping across read-chunk boundaries.
//
// Windows byte-mode pipes: ReadFile completes as soon as ANY data is available
// and reports only the bytes buffered at that moment, so the 3-byte UTF-8 BOM
// (EF BB BF) can arrive split across reads (e.g. "EF BB" then "BF..."). A
// per-chunk prefix test cannot reassemble it and the BOM leaks into the first
// line. POSIX regular-file redirects (`< file`) and single-write pipes return
// the whole stream in one read(), so they never split and keep the simpler
// per-chunk strip.
//
// This state machine holds an unconfirmed 1-2 byte BOM prefix across reads.
// The stream head is decided exactly once:
//   - the full BOM arrives -> every BOM byte is dropped;
//   - a non-BOM byte cannot continue the held prefix -> the held bytes are
//     real stream data and are re-emitted in front of the current chunk (so a
//     stream that genuinely begins with 0xEF is preserved);
//   - the first byte is not 0xEF -> no BOM; every later chunk passes through.
class StdinBomStreamState {
 public:
  // Mutates `chunk` in place: strips a confirmed stream-head BOM, holds an
  // unconfirmed prefix (leaving `chunk` empty), or re-emits a rejected prefix
  // followed by `chunk`.
  void Strip(std::string &chunk) {
    static const unsigned char kUtf8Bom[3] = {0xEF, 0xBB, 0xBF};
    if (!pending_) {
      return;  // stream head already decided
    }
    const size_t headLen = head_.size();
    if (headLen > 0) {
      const size_t need = 3 - headLen;
      const size_t avail = std::min(need, chunk.size());
      size_t match = 0;
      while (match < avail && static_cast<unsigned char>(chunk[match]) == kUtf8Bom[headLen + match]) {
        ++match;
      }
      if (match == avail && avail == need) {
        // The current chunk completes the BOM: strip prefix + completing bytes.
        std::string rest = chunk.substr(need);
        head_.clear();
        pending_ = false;
        chunk.swap(rest);
        return;
      }
      if (match == avail && avail < need) {
        // Chunk ended mid-BOM: keep holding the growing prefix.
        head_.append(chunk, 0, match);
        chunk.clear();
        return;
      }
      // A byte that cannot continue the BOM: the held prefix is real data.
      std::string combined;
      combined.reserve(head_.size() + chunk.size());
      combined.append(head_);
      combined.append(chunk);
      head_.clear();
      pending_ = false;
      chunk.swap(combined);
      return;
    }
    if (chunk.empty()) {
      return;
    }
    if (static_cast<unsigned char>(chunk[0]) != kUtf8Bom[0]) {
      // The stream head is definitively not a BOM.
      pending_ = false;
      return;
    }
    if (chunk.size() >= 3) {
      if (static_cast<unsigned char>(chunk[1]) == kUtf8Bom[1] && static_cast<unsigned char>(chunk[2]) == kUtf8Bom[2]) {
        chunk.erase(0, 3);
      }
      pending_ = false;
      return;
    }
    // A 1-2 byte prefix that can still be the start of a BOM: hold it until the
    // next chunk decides.
    size_t match = 0;
    while (match < chunk.size() && static_cast<unsigned char>(chunk[match]) == kUtf8Bom[match]) {
      ++match;
    }
    if (match == chunk.size()) {
      head_.append(chunk, 0, match);
      chunk.clear();
      return;
    }
    // A non-BOM byte followed the leading EF: not a BOM after all.
    pending_ = false;
  }

  // End-of-stream: the stream cannot continue, so an unconfirmed prefix was
  // real data after all. Returns true and moves the held bytes into `out`
  // when a prefix was pending (the caller must push `out` BEFORE signalling
  // EOF so ordering is preserved); returns false when nothing was held.
  bool FlushPending(std::string &out) {
    if (head_.empty()) {
      return false;
    }
    out = std::move(head_);
    // A moved-from std::string is in a valid but unspecified state, so the
    // empty() test above would be unreliable without this reset: clear keeps
    // a second flush (and any later Strip) a well-defined no-op.
    head_.clear();
    pending_ = false;
    return true;
  }

 private:
  bool pending_{true};  // true until the stream head is decided
  std::string head_;    // unconfirmed 1-2 byte BOM prefix
};

}  // namespace vm
}  // namespace lang

#endif  // LANG_C_VM_STDIN_BOM_H_
