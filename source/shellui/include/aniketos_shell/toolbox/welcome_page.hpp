/* The Welcome page: shown in place of the Toolbox until first-run setup is
 * done. It asks whether to import from another HEN. */
#pragma once

#include <string>

namespace WelcomePage {

bool Done();
void GenerateXml(std::string &xml);

} // namespace WelcomePage

/* The setup page shown after Welcome. */
namespace SetupPage {

void GenerateXml(std::string &xml);

} // namespace SetupPage
