/* The Welcome page: shown in place of the Toolbox until first-run setup is
 * done. It asks whether to import from another HEN. */
#pragma once

#include <string>

namespace WelcomePage {

bool Done();
void GenerateXml(std::string &xml);

} // namespace WelcomePage

/* Step two of first-run setup (setup.xml); also opened from Preferences. */
namespace SetupPage {

void GenerateXml(std::string &xml);

} // namespace SetupPage
