// HTTP-style authentication for the stream endpoints: RFC 2617 Digest for RTSP
// (the only scheme common players understand) and Basic for the HTTP server
// (browsers prompt natively). Both share the credentials from settings::.
#pragma once

#include <string_view>

#include <WString.h>

namespace auth {

// Digest check for one RTSP request. `nonce` is the per-connection challenge
// the server sent in WWW-Authenticate.
bool digestOk(std::string_view method, std::string_view uri, std::string_view authorization,
              const String &user, const String &pass, const char *nonce);

// Basic check for one HTTP request ("Authorization: Basic ..." value).
bool basicOk(std::string_view authorization, const String &user, const String &pass);

}  // namespace auth
