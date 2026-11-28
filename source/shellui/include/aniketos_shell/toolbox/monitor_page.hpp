/* The hardware monitor page. It refreshes once a second while shown. */
#pragma once

#include <string>

namespace MonitorPage {

void GenerateXml(std::string &xml);
/* UI thread, every frame. */
void Tick();

} // namespace MonitorPage
