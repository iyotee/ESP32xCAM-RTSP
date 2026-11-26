#include "Auth.h"

#include <MD5Builder.h>
#include <string.h>

#include "config.h"

namespace auth {
namespace {

String md5Of(const String &s) {
  MD5Builder m;
  m.begin();
  m.add(s);
  m.calculate();
  return m.toString();
}

// MD5 over up to three raw parts (no NUL-termination needed).
String md5Parts(const char *a, size_t alen, const char *b, size_t blen, const char *c = nullptr,
                size_t clen = 0) {
  MD5Builder m;
  m.begin();
  m.add(reinterpret_cast<const uint8_t *>(a), alen);
  m.add(reinterpret_cast<const uint8_t *>(b), blen);
  if (c != nullptr) m.add(reinterpret_cast<const uint8_t *>(c), clen);
  m.calculate();
  return m.toString();
}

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

// ---- Digest ------------------------------------------------------------------

struct DigestParams {
  char user[32] = {};
  char realm[32] = {};
  char nonce[48] = {};
  char uri[224] = {};
  char response[48] = {};
  char qop[8] = {};
  char nc[16] = {};
  char cnonce[40] = {};
};

void copyParam(char *dst, size_t cap, std::string_view v) {
  const size_t n = v.size() < cap - 1 ? v.size() : cap - 1;
  memcpy(dst, v.data(), n);
  dst[n] = '\0';
}

// Parses `Digest k1="v1", k2=v2, ...` into fixed-size fields; unknown keys are
// skipped. Quoted values may contain commas/spaces.
bool parseDigest(std::string_view h, DigestParams &p) {
  if (h.size() < 7 || !iequals(h.substr(0, 6), "Digest")) return false;
  h.remove_prefix(6);
  while (!h.empty()) {
    while (!h.empty() && (h.front() == ' ' || h.front() == ',' || h.front() == '\t')) h.remove_prefix(1);
    if (h.empty()) break;
    const size_t eq = h.find('=');
    if (eq == std::string_view::npos) return false;
    std::string_view key = h.substr(0, eq);
    while (!key.empty() && (key.back() == ' ' || key.back() == '\t')) key.remove_suffix(1);
    h.remove_prefix(eq + 1);
    while (!h.empty() && (h.front() == ' ' || h.front() == '\t')) h.remove_prefix(1);
    std::string_view value;
    if (!h.empty() && h.front() == '"') {
      h.remove_prefix(1);
      const size_t end = h.find('"');
      if (end == std::string_view::npos) return false;
      value = h.substr(0, end);
      h.remove_prefix(end + 1);
    } else {
      const size_t comma = h.find(',');
      value = h.substr(0, comma);
      while (!value.empty() && (value.back() == ' ' || value.back() == '\t')) value.remove_suffix(1);
      h.remove_prefix(comma == std::string_view::npos ? h.size() : comma);
    }
    if (iequals(key, "username")) copyParam(p.user, sizeof(p.user), value);
    else if (iequals(key, "realm")) copyParam(p.realm, sizeof(p.realm), value);
    else if (iequals(key, "nonce")) copyParam(p.nonce, sizeof(p.nonce), value);
    else if (iequals(key, "uri")) copyParam(p.uri, sizeof(p.uri), value);
    else if (iequals(key, "response")) copyParam(p.response, sizeof(p.response), value);
    else if (iequals(key, "qop")) copyParam(p.qop, sizeof(p.qop), value);
    else if (iequals(key, "nc")) copyParam(p.nc, sizeof(p.nc), value);
    else if (iequals(key, "cnonce")) copyParam(p.cnonce, sizeof(p.cnonce), value);
  }
  return p.user[0] != '\0' && p.response[0] != '\0';
}

// ---- Basic -------------------------------------------------------------------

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

bool digestOk(std::string_view method, std::string_view uri, std::string_view authorization,
              const String &user, const String &pass, const char *nonce) {
  DigestParams p;
  if (!parseDigest(authorization, p)) return false;
  if (strcmp(p.realm, cfg::kAuthRealm) != 0 || strcmp(p.nonce, nonce) != 0) return false;
  if (strlen(p.uri) != uri.size() || memcmp(p.uri, uri.data(), uri.size()) != 0) return false;
  if (strcmp(p.user, user.c_str()) != 0) return false;
  // We only advertise qop=auth; a client answering anything else cannot match.
  if (p.qop[0] != '\0' && strcmp(p.qop, "auth") != 0) return false;

  const String ha1 = md5Of(String(p.user) + ":" + cfg::kAuthRealm + ":" + pass);
  const String ha2 = md5Parts(method.data(), method.size(), ":", 1, uri.data(), uri.size());
  String expected;
  if (p.qop[0] != '\0') {
    expected = md5Of(ha1 + ":" + p.nonce + ":" + p.nc + ":" + p.cnonce + ":" + p.qop + ":" + ha2);
  } else {
    expected = md5Of(ha1 + ":" + p.nonce + ":" + ha2);
  }
  return iequals(std::string_view(p.response), expected.c_str());
}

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
