/* Native (non-ALang) ConPTY input-loss probe child.
 *
 * Mirrors agent/pty_input_drop/fixture_repaint.al byte-for-byte at the Win32
 * level: the same raw console mode ALang's EnableRaw applies, the same two
 * WriteFile repaint calls per 20ms frame, and the same
 * WaitForSingleObject + HasCharInputOnConsole + single-shot ReadFile readRaw
 * pattern the ALang runtime uses in VT input mode (lang/c/vm/vm.cc). A
 * repaint thread + a reader thread mirror the fixture's coroutine concurrency.
 *
 * Purpose: decide whether the residual keystroke loss inside a ConPTY session
 * is an OS/ConPTY-level defect or an ALang-runtime defect. If this native
 * child loses keys under the same driver (agent/pty_input_drop/driver_repaint.al
 * with AL_TEST_BIN pointing here), the loss is upstream of ALang.
 *
 * Verdict protocol shared with the ALang fixture:
 *   - prints "repaint-app ready\n" once raw mode is set;
 *   - echoes every input byte as "KEY:<seq>:<ord>\n";
 *   - exits 0 on 'k' or 0x03, exits 3 after the 30s deadline.
 */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>

static HANDLE g_hIn = INVALID_HANDLE_VALUE;
static HANDLE g_hOut = INVALID_HANDLE_VALUE;
static DWORD g_oldInMode = 0;
static DWORD g_oldOutMode = 0;
static volatile LONG g_running = 1;
/* AL_PROBE_ONEWRITE=1 merges the two frame lines into a single WriteFile
 * (mitigation probe, same flag as fixture_repaint.al: fewer, larger output
 * ops narrow the ConPTY parser interleave windows the injected key can be
 * swallowed in). */
static int g_oneWrite = 0;
/* AL_NATIVE_CHILD_MODE=rec switches the reader to record mode (no VT input
 * bit; ReadConsoleInput drain, the runtime's non-VT raw path). The default
 * mirrors the VT-input ReadFile path. Record mode answers whether a key lost
 * during the repaint storm ever becomes a console record at all: if record
 * mode also loses it, ConPTY dropped it before the record existed; if record
 * mode is clean, the loss is in the record->bytes VT conversion. */
static int g_recMode = 0;

/* Same raw bits as EnableRaw (vm.cc): clear line/echo/quick-edit/processed,
 * add VT input. Same output bits: add VT processing. */
static int EnableRawMirror(void) {
  g_hIn = GetStdHandle(STD_INPUT_HANDLE);
  g_hOut = GetStdHandle(STD_OUTPUT_HANDLE);
  if (g_hIn == INVALID_HANDLE_VALUE || g_hOut == INVALID_HANDLE_VALUE) {
    return 0;
  }
  DWORD inMode = 0;
  if (!GetConsoleMode(g_hIn, &inMode)) {
    return 0;
  }
  if (!GetConsoleMode(g_hOut, &g_oldOutMode)) {
    return 0;
  }
  g_oldInMode = inMode;
  DWORD raw = inMode & ~(ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT | ENABLE_QUICK_EDIT_MODE | ENABLE_PROCESSED_INPUT);
  if (!g_recMode) {
    raw |= ENABLE_VIRTUAL_TERMINAL_INPUT;
  }
  if (!SetConsoleMode(g_hIn, raw)) {
    raw &= ~ENABLE_VIRTUAL_TERMINAL_INPUT;
    if (!SetConsoleMode(g_hIn, raw)) {
      return 0;
    }
  }
  SetConsoleMode(g_hOut, g_oldOutMode | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
  return 1;
}

static void RestoreConsole(void) {
  if (g_hIn != INVALID_HANDLE_VALUE) {
    SetConsoleMode(g_hIn, g_oldInMode);
  }
  if (g_hOut != INVALID_HANDLE_VALUE) {
    SetConsoleMode(g_hOut, g_oldOutMode);
  }
}

/* Mirror of HasCharInputOnConsole (vm.cc): drain non-producing records so a
 * producing one sits at the head for ReadFile. Returns 1 when ReadFile can
 * proceed. */
static int HasCharInputOnConsoleMirror(void) {
  for (;;) {
    DWORD numEvents = 0;
    if (!GetNumberOfConsoleInputEvents(g_hIn, &numEvents) || numEvents == 0) {
      return 0;
    }
    INPUT_RECORD rec;
    DWORD peeked = 0;
    if (!PeekConsoleInput(g_hIn, &rec, 1, &peeked) || peeked != 1) {
      return 0;
    }
    if (rec.EventType == KEY_EVENT && rec.Event.KeyEvent.bKeyDown &&
        rec.Event.KeyEvent.uChar.UnicodeChar != 0) {
      return 1;
    }
    /* VT-convertible no-char key-downs count as producing in the runtime;
     * for plain 'k' injections the char check above suffices, keep the
     * simple mirror. */
    if (rec.EventType == KEY_EVENT && rec.Event.KeyEvent.bKeyDown) {
      return 1;
    }
    DWORD consumed = 0;
    if (!ReadConsoleInput(g_hIn, &rec, 1, &consumed) || consumed != 1) {
      return 0;
    }
  }
}

/* Mirror of the StdinReadyCallback VT-input read path (vm.cc): single-shot
 * ReadFile only when a producing record leads the queue. Returns the number
 * of bytes read (0 when nothing producing is pending). */
static int ReadRawOnce(unsigned char *buf, int bufSize) {
  if (g_recMode) {
    /* Mirror of DrainConsoleRecords (vm.cc): record-mode raw path. Push
     * character-bearing key-downs; drain everything else. */
    int produced = 0;
    for (;;) {
      DWORD numEvents = 0;
      if (!GetNumberOfConsoleInputEvents(g_hIn, &numEvents) || numEvents == 0) {
        break;
      }
      INPUT_RECORD rec;
      DWORD numRead = 0;
      if (!ReadConsoleInput(g_hIn, &rec, 1, &numRead) || numRead != 1) {
        break;
      }
      if (rec.EventType == WINDOW_BUFFER_SIZE_EVENT) {
        continue;
      }
      if (rec.EventType != KEY_EVENT || !rec.Event.KeyEvent.bKeyDown) {
        continue;
      }
      if (rec.Event.KeyEvent.uChar.UnicodeChar == 0) {
        continue;
      }
      if (produced < bufSize) {
        buf[produced++] = (unsigned char)rec.Event.KeyEvent.uChar.UnicodeChar;
      }
    }
    return produced;
  }
  if (WaitForSingleObject(g_hIn, 0) != WAIT_OBJECT_0) {
    return 0;
  }
  if (!HasCharInputOnConsoleMirror()) {
    return 0;
  }
  DWORD n = 0;
  if (!ReadFile(g_hIn, buf, (DWORD)bufSize, &n, NULL) || n == 0) {
    return 0;
  }
  return (int)n;
}

static void EmitLine(const char *s, DWORD len) {
  DWORD written = 0;
  WriteFile(g_hOut, s, len, &written, NULL);
}

static DWORD WINAPI PaintLoop(LPVOID arg) {
  (void)arg;
  long frame = 0;
  char line1[128];
  char line2[128];
  char joined[256];
  while (InterlockedCompareExchange(&g_running, 1, 1) == 1) {
    frame += 1;
    int l1 = _snprintf(line1, sizeof(line1), "\x1b[H\x1b[KRPLT f=%ld aaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\n", frame);
    int l2 = _snprintf(line2, sizeof(line2), "\x1b[8Brplt b=%ld bbbbbbbbbbbbbbbbbbbbbbbbbbbbbb\n", frame);
    if (g_oneWrite && l1 > 0 && l2 > 0 && l1 + l2 < (int)sizeof(joined)) {
      memcpy(joined, line1, (size_t)l1);
      memcpy(joined + l1, line2, (size_t)l2);
      EmitLine(joined, (DWORD)(l1 + l2));
    } else {
      if (l1 > 0) {
        EmitLine(line1, (DWORD)l1);
      }
      if (l2 > 0) {
        EmitLine(line2, (DWORD)l2);
      }
    }
    Sleep(20);
  }
  return 0;
}

int main(int argc, char **argv) {
  (void)argc;
  (void)argv;
  char modeBuf[32];
  if (GetEnvironmentVariableA("AL_NATIVE_CHILD_MODE", modeBuf, sizeof(modeBuf)) == 3 &&
      _strnicmp(modeBuf, "rec", 3) == 0) {
    g_recMode = 1;
  }
  if (GetEnvironmentVariableA("AL_PROBE_ONEWRITE", modeBuf, sizeof(modeBuf)) == 1 && modeBuf[0] == '1') {
    g_oneWrite = 1;
  }
  if (!EnableRawMirror()) {
    fprintf(stderr, "native-child: raw mode failed\n");
    return 2;
  }
  EmitLine("repaint-app ready\n", 18);

  HANDLE painter = CreateThread(NULL, 0, PaintLoop, NULL, 0, NULL);
  unsigned long start = GetTickCount();
  long seq = 0;
  unsigned char buf[256];
  for (;;) {
    int n = ReadRawOnce(buf, (int)sizeof(buf));
    if (n > 0) {
      for (int i = 0; i < n; ++i) {
        unsigned char b = buf[i];
        if (b == 'k' || b == 0x03) {
          InterlockedExchange(&g_running, 0);
          WaitForSingleObject(painter, 200);
          CloseHandle(painter);
          RestoreConsole();
          EmitLine("bye\n", 4);
          return 0;
        }
        seq += 1;
        char line[64];
        int len = _snprintf(line, sizeof(line), "KEY:%ld:%d\n", seq, (int)b);
        if (len > 0) {
          EmitLine(line, (DWORD)len);
        }
      }
      continue;
    }
    if (GetTickCount() - start > 30000) {
      InterlockedExchange(&g_running, 0);
      WaitForSingleObject(painter, 200);
      CloseHandle(painter);
      RestoreConsole();
      return 3;
    }
    Sleep(1);
  }
}
