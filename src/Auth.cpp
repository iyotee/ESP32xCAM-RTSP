#include "Auth.h"

#include <string.h>

namespace auth {
namespace {

bool iequals(std::string_view a, std::string_view b) {
  if (a.size() != b.size()) return false;
  for (size_t i = 0; i < a.size(); ++i) {
    char x = a[i], y = b[i];
    if (x >= 'A' && x <= 'Z') x = char(x + 32);
    if (y >= 'A' && y <= 'Z') y = char(y + 32);
    if (x != y) return false;
  }
  return true;
}

bool basicDecode(const char *in, size_t len, char *out, size_t cap) {
  auto val = [](char c) -> int {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
  };
  size_t o = 0;
  uint32_t acc = 0;
  int bits = 0;
  for (size_t i = 0; i < len; ++i) {
    if (in[i] == '=') break;
    const int v = val(in[i]);
    if (v < 0) continue;  // skip whitespace/invalid characters
    acc = (acc << 6) | uint32_t(v);
    bits += 6;
    if (bits >= 8) {
      bits -= 8;
      if (o + 1 >= cap) return false;
      out[o++] = char((acc >> bits) & 0xFF);
    }
  }
  out[o] = '\0';
  return true;
}

}  // namespace

bool basicOk(std::string_view authorization, const String &user, const String &pass) {
  if (authorization.size() < 6 || !iequals(authorization.substr(0, 5), "Basic")) return false;
  authorization.remove_prefix(5);
  while (!authorization.empty() && (authorization.front() == ' ' || authorization.front() == '\t')) {
    authorization.remove_prefix(1);
  }
  if (authorization.size() > 128) return false;
  char decoded[160];
  if (!basicDecode(authorization.data(), authorization.size(), decoded, sizeof(decoded))) return false;
  const char *colon = strchr(decoded, ':');
  if (colon == nullptr) return false;
  const size_t ulen = size_t(colon - decoded);
  return ulen == user.length() && memcmp(decoded, user.c_str(), ulen) == 0 &&
         strcmp(colon + 1, pass.c_str()) == 0;
}

}  // namespace auth
