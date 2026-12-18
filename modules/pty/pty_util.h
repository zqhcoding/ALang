#ifndef __PTY_UTIL_H__
#define __PTY_UTIL_H__

#include "lang_module.h"

#include <string>
#include <vector>

// RaiseError wrapper: assemble the length-prefixed report on the stack and
// hand it to the VM's error channel (the report fires as a typed exception
// at the call boundary; the caller returns right after).
static void RaiseErr(LangModuleApi *api, const char *typeName, const char *msg) {
  LangErrorInfo info{};
  info.structSize = sizeof(LangErrorInfo);
  info.typeName = typeName;
  info.msg = msg;
  api->RaiseError(api, &info);
}

static void RaiseErrEx(LangModuleApi *api, const char *typeName, const char *msg, const char *const *attrNames,
                       const LangSlot *attrValues, int attrCount) {
  LangErrorInfo info{};
  info.structSize = sizeof(LangErrorInfo);
  info.typeName = typeName;
  info.msg = msg;
  info.attrNames = attrNames;
  info.attrValues = attrValues;
  info.attrCount = attrCount;
  api->RaiseError(api, &info);
}

// Borrows a raw Object pointer as a container slot for the Get/Set protocol
// entries. The container argument is never consumed, so no pin is taken.
inline LangSlot ObjSlot(void *obj) {
  LangSlot s{};
  s.type = LANG_SLOT_OBJECT;
  s.value.objVal = obj;
  return s;
}

// Collect argv from an ALang list slot into a std::vector<std::string>.
// Each string is copied because ApiListIter frees the underlying strings
// after each callback. Returns 0 on success, -1 on failure (non-string
// element or empty list).
static inline int BuildArgvFromList(LangModuleApi *api, const LangSlot *listSlot, std::vector<std::string> &argv) {
  struct Ctx {
    std::vector<std::string> *argv;
    bool hasError;
  };
  Ctx ctx;
  ctx.argv = &argv;
  ctx.hasError = false;

  LangSlot iterSlot3 = api->Iter(api, *listSlot, LANG_READ_HAND_OUT);
  LangSlot iterKey3{};
  iterKey3.type = LANG_SLOT_VOID;
  LangSlot iterVal3{};
  iterVal3.type = LANG_SLOT_VOID;
  while (api->Next(api, iterSlot3, &iterKey3, &iterVal3)) {
    if ([](LangModuleApi *api, LangSlot *elem, void *userCtx) -> int {
          auto *ctx = static_cast<Ctx *>(userCtx);
          if (elem->type != LANG_SLOT_STRING) {
            ctx->hasError = true;
            return 1;
          }
          ctx->argv->push_back(std::string(elem->value.strVal));
          return 0;
        }(api, &iterVal3, &ctx) != 0) {
      break;
    }
  };

  if (ctx.hasError) {
    return -1;
  }
  if (argv.empty()) {
    return -1;
  }
  return 0;
}

// Shared terminal-size range check for spawn(rows, cols) and setSize(rows,
// cols): the window the kernel accepts is 1..65535 (a wrapped or zero size
// would reach the child's stty as 0/65535/aliased values). Type checks stay
// at each call site (spawn's defaulted arms skip absent args). Returns 0
// when valid; throws the range ValueError otherwise.
static inline int PtyValidateSizeRange(LangModuleApi *api, long long r, long long c) {
  if (r < 1 || r > 65535 || c < 1 || c > 65535) {
    RaiseErr(api, "ValueError", "pty: rows and cols must be within 1..65535");
    return -1;
  }
  return 0;
}

// Lenient UTF-8 decode for terminal output: a multi-byte sequence split
// across reads must not reach the VM as an invalid string. Valid sequences
// copy through; a byte that cannot start (or complete) a sequence becomes
// one U+FFFD; an incomplete TRAILING sequence stays out of the result and
// is returned as the residual, which the caller stores so the next read
// completes it. Returns the decoded text (NUL-free; callers enforce their
// own NUL contract on the reassembled buffer before decoding) and the
// carry-over bytes.
static inline std::string PtyLenientUtf8Decode(const std::string &buf, std::string &residual) {
  residual.clear();
  std::string clean;
  clean.reserve(buf.size());
  size_t i = 0;
  while (i < buf.size()) {
    const unsigned char c = static_cast<unsigned char>(buf[i]);
    size_t len = 0;
    if (c < 0x80) {
      len = 1;
    } else if ((c & 0xE0) == 0xC0) {
      len = 2;
    } else if ((c & 0xF0) == 0xE0) {
      len = 3;
    } else if ((c & 0xF8) == 0xF0) {
      len = 4;
    }
    if (len > 0 && i + len <= buf.size()) {
      bool ok = true;
      for (size_t k = 1; k < len; ++k) {
        if ((static_cast<unsigned char>(buf[i + k]) & 0xC0) != 0x80) {
          ok = false;
          break;
        }
      }
      if (ok) {
        clean.append(buf, i, len);
        i += len;
        continue;
      }
    }
    if (len > 0 && i + len > buf.size()) {
      // Incomplete sequence ending exactly at the buffer end: the next
      // read may deliver the continuation bytes, so carry them instead of
      // corrupting the character with a premature U+FFFD.
      residual.assign(buf, i, buf.size() - i);
      break;
    }
    // A genuinely invalid byte (bad lead or broken continuation): one
    // replacement per byte, same shape as os.spawn's lenient decode.
    clean += "\xEF\xBF\xBD";
    i += 1;
  }
  return clean;
}

// The read-side UTF-8 carry-over attribute: an incomplete trailing
// multi-byte sequence from a previous read() waits here so the next read
// completes it instead of emitting a corrupted character.
static inline std::string PtyGetPendingBytes(LangModuleApi *api, void *obj) {
  LangSlot s =
    api->Get(api, ObjSlot(obj), api->MakeString(api, "__pendingBytes", strlen("__pendingBytes")), LANG_READ_HAND_OUT);
  if (s.type == LANG_SLOT_BYTES && s.value.ptrVal != nullptr) {
    auto *buf = static_cast<LangBytesBuffer *>(s.value.ptrVal);
    return std::string(buf->data, buf->len);
  }
  return "";
}

static inline void PtySetPendingBytes(LangModuleApi *api, void *obj, const std::string &data) {
  api->Set(api, ObjSlot(obj), api->MakeString(api, "__pendingBytes", strlen("__pendingBytes")),
           api->MakeBytes(api, data.data(), data.size()), LANG_SET_PUT);
}

// String-form read result: prepend the pending carry-over, enforce the
// NUL contract on the reassembled buffer (the text view cannot carry
// embedded NULs - readBytes is the byte-exact form), decode leniently
// with the residual tail kept for the next read, and hand back the clean
// string. Every pty.read string return funnels here so a multi-byte
// sequence split across reads is never observed as invalid UTF-8.
static inline LangSlot PtyMakeReadString(LangModuleApi *api, void *obj, const char *data, size_t len) {
  std::string buf = PtyGetPendingBytes(api, obj);
  buf.append(data != nullptr ? data : "", len);
  if (buf.find('\0') != std::string::npos) {
    RaiseErr(api, "ValueError", "pty.read: output contains NUL bytes (use readBytes)");
    return api->MakeString(api, "", 0);
  }
  std::string residual;
  std::string clean = PtyLenientUtf8Decode(buf, residual);
  PtySetPendingBytes(api, obj, residual);
  return api->MakeString(api, clean.data(), clean.size());
}

// Bytes-form read result: the pending carry-over belongs to the byte
// stream, so readBytes delivers pending + chunk and clears the carry-over
// (raw passthrough, no decode).
static inline LangSlot PtyMakeReadBytes(LangModuleApi *api, void *obj, const char *data, size_t len) {
  std::string buf = PtyGetPendingBytes(api, obj);
  buf.append(data != nullptr ? data : "", len);
  PtySetPendingBytes(api, obj, "");
  return api->MakeBytes(api, buf.data(), buf.size());
}

#endif  // __PTY_UTIL_H__
