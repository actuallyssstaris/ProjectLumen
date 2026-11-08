#pragma once

/* What util sends of the x5Guard diagnostics report (host-tested in
   source/util/tests). The full x5guard_diag.json (ShellUI's
   Table::ReportJson) stays on the console as it is; the relay gets a summary
   and a compact copy that always parses and always fits. */

#include <cstddef>
#include <string>

namespace onion::x5guard_diag {

struct Sent {
  /* "firmware: 13.42\nx5Guard diagnostics: 55 lookups missing in A, B
     (model).\n": the relay's card reads these lines. */
  std::string summary;
  /* One line, scrubbed like a report, valid JSON; empty when the full report
     could not be read. Components with a miss or a feature off keep their
     missing targets; the others are only {"name":hits} in "ok". When even
     that is too big, the least useful parts go first and "truncated":1 says
     so. */
  std::string json;
};

/* summary.size() + json.size() <= max_bytes. */
Sent ForReport(const std::string &full_json, size_t max_bytes);

} // namespace onion::x5guard_diag
