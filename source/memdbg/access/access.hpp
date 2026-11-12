/* Memory Debugger: processes and memory of the console (see NOTES.md). */
#pragma once

#include "memdbg/types.hpp"

namespace memdbg {

/* Console only (access_ps5.cpp). Accesses it opens may outlive it. */
std::unique_ptr<ProcessSource> make_console_process_source();

} // namespace memdbg
