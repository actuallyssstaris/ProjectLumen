/* The Mods page lists every installed mod per game. The Patches page holds
 * the patch engine and the patch bundle. */
#pragma once

#include <string>

namespace ModsPage {

void GenerateXml(std::string &xml);

} // namespace ModsPage

namespace PatchesPage {

void GenerateXml(std::string &xml);

} // namespace PatchesPage
