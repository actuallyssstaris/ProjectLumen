/* The Apps store page: homebrew apps from a ProsperoStore-format catalog. */
#pragma once

#include <string>

namespace AppsPage {

void GenerateXml(std::string &xml);
/* UI thread, every frame. */
void Tick();

} // namespace AppsPage
