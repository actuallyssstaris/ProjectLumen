/* Network tests for Toolbox > Network: an internet check and a speed test.
 * One test runs at a time, on its own thread. ShellUI asks for the state
 * once a second while the page is shown. */
#pragma once

#include <string>

namespace lumen::net_test {

/* kind: "internet" or "speed". False when a test already runs. */
bool start(const std::string &kind);
void cancel();
/* {"state": idle|running|ok|error, "kind", "progress", "latency_ms",
 *  "mbps", "error"} */
std::string status_json();

} // namespace lumen::net_test
