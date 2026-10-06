#ifndef __PTY_DA1_HANDSHAKE_H__
#define __PTY_DA1_HANDSHAKE_H__

#ifdef _WIN32

#include <atomic>
#include <memory>

// ConPTY DA1 handshake registry (Windows).
//
// ConPTY does not deliver pty input to the child until the terminal host
// answers its device-attributes query, and it discards everything written
// before its input parser is up. This registry implements the query-driven
// answer: the pty output read path scans every chunk for the DA1 query
// (ESC[c) and answers once (ESC[?6c) on the pty input pipe, so the response
// lands exactly when ConPTY shows the query - independent of system load. A
// short blind burst right after spawn stays as the fallback for the window
// before the host reads any output.
//
// All functions are thread-safe. Entries are keyed by the ORIGINAL pty
// input write handle value (a closed handle value can be reused by a later
// spawn, so an entry lives from Da1Register until Da1Unregister only).

// Register a pty. `pipeDup` is a duplicate of the pty input write pipe; the
// registry owns and closes it. `cancel` is the shared burst stop flag (also
// held by the burst worker).
void Da1Register(void *key, void *pipeDup, std::shared_ptr<std::atomic<bool>> cancel);

// Unregister (pty close): cancels the burst, closes the owned pipe.
void Da1Unregister(void *key);

// Stop the startup burst only (user input is flowing). Query-driven
// answering stays armed so later child queries still get answered.
void Da1CancelBurst(void *key);

// One burst-worker tick: writes the DA1 response on the registered pipe
// unless the burst was cancelled or the pty is gone. Returns false when the
// worker must stop.
bool Da1BurstTick(void *key);

// Scan an output chunk for the DA1 query (ESC[c), seeded with the trailing
// bytes of the previous chunk so a query split across two reads still
// matches. On a hit: answer once on the registered pipe and cancel the
// burst. Returns true when a query was answered.
bool Da1OnOutputChunk(void *key, const char *buf, int n);

#endif  // _WIN32
#endif  // __PTY_DA1_HANDSHAKE_H__
