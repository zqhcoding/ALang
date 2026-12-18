#ifndef __PTY_DA1_HANDSHAKE_H__
#define __PTY_DA1_HANDSHAKE_H__

#ifdef _WIN32

#include <atomic>
#include <memory>

// ConPTY DA1 handshake registry (Windows).
//
// Conhost builds differ in their device-attributes handshake: some emit the
// DA1 query (ESC[c) into the pty output stream when the first client
// attaches, some never emit it. ConPTY consumes only the FIRST DA1 response
// it sees; every later response written into the input pipe passes through
// its parser verbatim into the child's console input buffer (measured: a
// raw-mode key read then returned ESC [ ? 6 c ahead of the injected key).
//
// This registry answers the query-driven case: the pty output read path
// scans every chunk for the DA1 query (ESC[c) and answers once (ESC[?6c) on
// the pty input pipe, so the response lands exactly when a querying conhost
// shows the query. A pty is answered at most once; later query hits write
// nothing, because the extra response can never reach a querying program as
// a DA1 reply - it only pollutes the input stream of whatever reads next.
// On the never-query builds the registry writes nothing at all: their input
// path opens without a response, and any unprompted response we wrote would
// be pure child-visible pollution (the former blind startup burst was
// removed for exactly that reason).
//
// All functions are thread-safe. Entries are keyed by the ORIGINAL pty
// input write handle value (a closed handle value can be reused by a later
// spawn, so an entry lives from Da1Register until Da1Unregister only).

// Register a pty. `pipeDup` is a duplicate of the pty input write pipe; the
// registry owns and closes it.
void Da1Register(void *key, void *pipeDup);

// Unregister (pty close): closes the owned pipe.
void Da1Unregister(void *key);

// Scan an output chunk for the DA1 query (ESC[c), seeded with the trailing
// bytes of the previous chunk so a query split across two reads still
// matches. On the first hit: answer once on the registered pipe. Later hits
// write nothing. Returns true when a query was seen.
bool Da1OnOutputChunk(void *key, const char *buf, int n);

#endif  // _WIN32
#endif  // __PTY_DA1_HANDSHAKE_H__
