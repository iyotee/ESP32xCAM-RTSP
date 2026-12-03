// Query-string helpers for the tiny HTTP server. Only the request line is ever
// examined: header values must never act as parameters.
#pragma once

#include <stddef.h>

namespace httpquery {

// Value of `name=` in the request's query string, percent-decoded into `out`
// (NUL-terminated, truncated at `cap`). nullptr when the parameter is absent.
const char *param(const char *request, const char *name, char *out, size_t cap);
// True when the query carries `name`, with or without a value.
bool has(const char *request, const char *name);
// The unauthenticated recovery paths: GET /settings whose whole query is
// "factory=1" or "authreset=1". Nothing else may ride along.
bool isRecoveryRequest(const char *request);

}  // namespace httpquery
