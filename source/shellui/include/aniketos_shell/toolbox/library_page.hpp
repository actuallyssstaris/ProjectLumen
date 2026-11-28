/* The Library page: every installed game and app. */
#pragma once

#include <string>

namespace LibraryPage {

void GenerateXml(std::string &xml);
/* Only the installed emulators. */
void GenerateArcadeXml(std::string &xml);

} // namespace LibraryPage
