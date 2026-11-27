// HTTP Basic authentication for the web server (browsers prompt natively).
// Credentials come from settings::.
#pragma once

#include <string_view>

#include <WString.h>

namespace auth {

// Basic check for one HTTP request ("Authorization: Basic ..." value).
bool basicOk(std::string_view authorization, const String &user, const String &pass);

}  // namespace auth
