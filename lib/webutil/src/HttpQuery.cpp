#include "HttpQuery.h"

#include <ctype.h>
#include <string.h>

namespace httpquery {
namespace {

bool endsTarget(char c) { return c == '\0' || c == ' ' || c == '\r' || c == '\n'; }

// First character after '?' in the request target ("GET <target> HTTP/1.1"),
// or nullptr when the target has no query.
const char *queryOf(const char *request) {
  const char *p = strchr(request, ' ');
  if (p == nullptr) return nullptr;
  for (++p; !endsTarget(*p); ++p) {
    if (*p == '?') return p + 1;
  }
  return nullptr;
}

// Value position of `name` (the '=' or the delimiter right after the key), or
// nullptr when the key is not in the query.
const char *findKey(const char *request, const char *name) {
  const char *p = queryOf(request);
  if (p == nullptr) return nullptr;
  const size_t n = strlen(name);
  while (!endsTarget(*p)) {
    if (strncmp(p, name, n) == 0 && (p[n] == '=' || p[n] == '&' || endsTarget(p[n]))) return p + n;
    while (*p != '&' && !endsTarget(*p)) ++p;  // skip this pair
    if (*p == '&') ++p;
  }
  return nullptr;
}

int hexValue(char c) { return c <= '9' ? c - '0' : (c | 32) - 'a' + 10; }

}  // namespace

const char *param(const char *request, const char *name, char *out, size_t cap) {
  const char *p = findKey(request, name);
  if (p == nullptr || *p != '=' || cap == 0) return nullptr;
  ++p;
  size_t i = 0;
  while (*p != '&' && !endsTarget(*p) && i + 1 < cap) {
    if (*p == '%' && isxdigit(static_cast<unsigned char>(p[1])) && isxdigit(static_cast<unsigned char>(p[2]))) {
      out[i++] = static_cast<char>(hexValue(p[1]) * 16 + hexValue(p[2]));
      p += 3;
    } else {
      out[i++] = *p++;
    }
  }
  out[i] = '\0';
  return out;
}

bool has(const char *request, const char *name) { return findKey(request, name) != nullptr; }

bool isRecoveryRequest(const char *request) {
  static constexpr const char *kAllowed[] = {"GET /settings?factory=1", "GET /settings?authreset=1"};
  for (const char *allowed : kAllowed) {
    const size_t n = strlen(allowed);
    if (strncmp(request, allowed, n) == 0 && request[n] == ' ') return true;
  }
  return false;
}

const char *headerValue(const char *request, const char *name, size_t *valueLen) {
  if (request == nullptr || name == nullptr || *name == '\0') return nullptr;
  const size_t nlen = strlen(name);
  const char *p = strstr(request, "\r\n");
  if (p == nullptr) return nullptr;
  p += 2;
  while (*p != '\0' && !(p[0] == '\r' && p[1] == '\n')) {
    const char *eol = strstr(p, "\r\n");
    const size_t lineLen = eol != nullptr ? size_t(eol - p) : strlen(p);
    if (lineLen > nlen && p[nlen] == ':') {
      bool match = true;
      for (size_t i = 0; i < nlen; ++i) {
        if (tolower(static_cast<unsigned char>(p[i])) != tolower(static_cast<unsigned char>(name[i]))) {
          match = false;
          break;
        }
      }
      if (match) {
        const char *v = p + nlen + 1;
        const char *end = p + lineLen;
        while (v < end && (*v == ' ' || *v == '\t')) ++v;
        while (end > v && (end[-1] == ' ' || end[-1] == '\t')) --end;
        if (valueLen != nullptr) *valueLen = size_t(end - v);
        return v;
      }
    }
    if (eol == nullptr) break;
    p = eol + 2;
  }
  return nullptr;
}

}  // namespace httpquery
