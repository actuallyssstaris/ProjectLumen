/* The network tools page. util runs the tests and the page polls it. */
#pragma once

#include <string>

namespace NetworkPage {

void GenerateXml(std::string &xml);
/* UI thread, every frame. */
void Tick();

} // namespace NetworkPage
