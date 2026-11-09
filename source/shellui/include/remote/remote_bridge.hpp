#pragma once

/* ShellUI end of the remote bridge to util (include/remote_protocol.hpp). */
namespace RemoteBridge {

/* Every frame, UI thread. The first call registers the ops and starts the
   bridge threads; then each call runs at most one queued UI-thread op and
   drives the approval dialog. Never blocks on I/O. */
void Tick();

} // namespace RemoteBridge
