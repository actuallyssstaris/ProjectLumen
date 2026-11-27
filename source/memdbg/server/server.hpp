/* The Memory Debugger's HTTP/JSON API (docs/memdbg.md, server/API.md): the
 * sessions, jobs and validation on top of the interfaces of server/api.hpp. */
#pragma once

#include "memdbg/types.hpp"
#include "server/api.hpp"
#include "server/http.hpp"

#include <functional>
#include <memory>

namespace memdbg {

struct ServerOptions {
  http::ServerOptions http;
  size_t max_sessions = 4;
  uint32_t max_read_bytes = 256 * 1024; /* one /read or /view/changes window */
  size_t max_page = 1000;               /* results per page */
  size_t default_page = 100;
  size_t max_value_bytes = 256;         /* a searched bytes/text value or pattern */
  size_t max_write_bytes = 64 * 1024;
  uint32_t max_entry_length = 4096;     /* a bytes/text table entry */
  /* Memory dumps: files land here (made on the first dump); empty: no dumps. */
  std::string dump_dir;
  uint64_t max_dump_bytes = 2ull << 30;     /* one dump */
  uint64_t dump_reserve_bytes = 1ull << 30; /* must stay free on the disk after a dump */
  /* One line when a scan, search or dump starts and one when it ends (kind, session, pid, where it
   * looks, hits, time), for the host's log: an incident can then be tied to an operation. May be
   * called from a job's thread. Empty: nothing is logged. */
  std::function<void(const std::string &)> log;
  /* The running game or app: its title id, "" when none. When set, only that process is listed and
   * attach refuses every other one. */
  std::function<std::string()> running_title;
};

class Server {
public:
  /* Both must outlive the server. */
  Server(ProcessSource &processes, api::Backend &backend, ServerOptions options = {});
  ~Server();
  Server(const Server &) = delete;
  Server &operator=(const Server &) = delete;

  /* Listens and serves on its own threads; false when the port is taken. */
  bool start();
  /* Stops serving, cancels the running jobs and drops every session. */
  void stop();
  uint16_t port() const;

  /* One request without a socket: what the transport calls, and the tests. */
  http::Response handle(const http::Request &request);

private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

} // namespace memdbg
