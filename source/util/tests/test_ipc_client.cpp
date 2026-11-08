/* Host test: a reply that arrives after the client gave up must not be read
 * as the reply to the next request. */
#include "test_harness.h"

#include <msg.hpp>
#include <onion/ipc_client.hpp>
#include <onion/ipc_server.hpp>

#include <cstring>
#include <poll.h>
#include <sys/socket.h>
#include <thread>
#include <unistd.h>

namespace {

int accept_within(int listener, int timeout_ms) {
  pollfd p{listener, POLLIN, 0};
  return poll(&p, 1, timeout_ms) == 1 ? accept(listener, nullptr, nullptr) : -1;
}

bool reply(int client, const char *var) {
  IPCMessage request{};
  if (onion::ipc_network_recv_full(client, &request, sizeof(request)) !=
      static_cast<int>(sizeof(request)))
    return false;
  IPCMessage answer{};
  answer.cmd = request.cmd;
  snprintf(answer.msg, sizeof(answer.msg), "%s",
           onion::ipc_format_reply_body(false, var).c_str());
  return onion::ipc_network_send_full(client, &answer, sizeof(answer)) ==
         static_cast<int>(sizeof(answer));
}

int test_late_reply_is_not_taken_for_the_next(void) {
  const int listener = onion::ipc_network_listen(CRIT_IPC_SOC);
  TEST_ASSERT_TRUE(listener >= 0);
  int second_connection = -1;
  std::thread daemon([&]() {
    const int first = accept_within(listener, 2000);
    if (first < 0)
      return;
    usleep(300 * 1000); /* busy past the client's timeout */
    (void)reply(first, "late");
    second_connection = accept_within(listener, 2000);
    if (second_connection >= 0)
      (void)reply(second_connection, "fresh");
    close(first);
  });

  IPC_Client &client = IPC_Client::getInstance(/*util=*/false);
  const int saved_timeout = client.recv_timeout_ms();
  client.set_recv_timeout_ms(100);
  std::string answer;
  TEST_ASSERT_TRUE(!client.IPCSendCommand(BREW_DAEMON_PID, answer));
  usleep(400 * 1000); /* the late reply is on its way now */
  client.set_recv_timeout_ms(2000);
  answer.clear();
  const bool ok = client.IPCSendCommand(BREW_DAEMON_PID, answer);
  daemon.join();
  client.set_recv_timeout_ms(saved_timeout);
  client.IPCCloseConnection();
  if (second_connection >= 0)
    close(second_connection);
  close(listener);
  unlink(CRIT_IPC_SOC);

  TEST_ASSERT_TRUE(second_connection >= 0); /* the timed-out socket was dropped */
  TEST_ASSERT_TRUE(ok);
  TEST_ASSERT_STREQ("fresh", answer.c_str());
  return 0;
}

} // namespace

extern "C" int test_ipc_client_suite(void) {
  return onion_test_run("ipc_client.late_reply_dropped",
                        test_late_reply_is_not_taken_for_the_next);
}
