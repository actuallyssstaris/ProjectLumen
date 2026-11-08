#pragma once

/* x5Guard diagnostics, once per frame (shell_features.cpp BeforeNativeFrame):
   writes the first report ~45 s after the first frame, then again at most
   every 30 s while new misses arrive, on a worker thread. With nothing new it
   is one atomic load: no clock, no I/O. */
namespace X5Guard::Diag {

void Tick();

} // namespace X5Guard::Diag
