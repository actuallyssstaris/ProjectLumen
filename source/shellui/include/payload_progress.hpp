#pragma once

#include "monodef.h"

#include <cstdint>
#include <string>
#include <string_view>

void payload_progress_show(uint32_t task_id);
bool payload_progress_open_page(void);
void generate_payload_progress_xml(std::string &xml_buffer);
void payload_progress_attach_panel(std::string_view id, MonoObject *widget);
void payload_progress_bind_page(MonoObject *page);
bool payload_progress_handle_popping(MonoObject *outgoing);
void shellui_poll_payload_progress(void);
/* The install or update running now, for screens outside the Toolbox (the
   Shell Menu's Modern Aniketos "Now" tab): false when none runs. `percent`
   is -1 while unknown. */
bool payload_progress_running(std::string &item, std::string &phase,
                              int &percent);
