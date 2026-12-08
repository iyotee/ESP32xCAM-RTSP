#include <unity.h>

#include <cstring>
#include <string>
#include <vector>

#include "HttpQuery.h"
#include "MultipartStream.h"
#include "TcpBudget.h"

void setUp() {}
void tearDown() {}

static void test_param_reads_a_value_from_the_request_line() {
  char v[16];
  const char *r = httpquery::param("GET /settings?framesize=11&quality=10 HTTP/1.1\r\n\r\n", "quality", v, sizeof(v));
  TEST_ASSERT_NOT_NULL(r);
  TEST_ASSERT_EQUAL_STRING("10", r);
}

static void test_param_decodes_percent_escapes_and_truncates() {
  char v[16];
  TEST_ASSERT_NOT_NULL(httpquery::param("GET /settings?path=live%2Fch0 HTTP/1.1\r\n", "path", v, sizeof(v)));
  TEST_ASSERT_EQUAL_STRING("live/ch0", v);
  char tiny[4];
  TEST_ASSERT_NOT_NULL(httpquery::param("GET /s?path=abcdef HTTP/1.1\r\n", "path", tiny, sizeof(tiny)));
  TEST_ASSERT_EQUAL_STRING("abc", tiny);
}

static void test_param_requires_the_whole_key() {
  char v[8];
  TEST_ASSERT_NULL(httpquery::param("GET /settings?authhttp=1 HTTP/1.1\r\n", "auth", v, sizeof(v)));
}

static void test_param_ignores_headers() {
  char v[8];
  const char *req = "GET /settings HTTP/1.1\r\nReferer: http://c/settings?factory=1\r\n\r\n";
  TEST_ASSERT_NULL(httpquery::param(req, "factory", v, sizeof(v)));
}

static void test_has_finds_a_flag_with_or_without_value() {
  TEST_ASSERT_TRUE(httpquery::has("GET /settings?export HTTP/1.1\r\n", "export"));
  TEST_ASSERT_TRUE(httpquery::has("GET /settings?a=1&export=1 HTTP/1.1\r\n", "export"));
  TEST_ASSERT_FALSE(httpquery::has("GET /settings?exported=1 HTTP/1.1\r\n", "export"));
  TEST_ASSERT_FALSE(httpquery::has("GET /settings HTTP/1.1\r\nX: ?export\r\n", "export"));
}

static void test_recovery_accepts_only_the_lone_parameter() {
  TEST_ASSERT_TRUE(httpquery::isRecoveryRequest("GET /settings?factory=1 HTTP/1.1\r\n\r\n"));
  TEST_ASSERT_TRUE(httpquery::isRecoveryRequest("GET /settings?authreset=1 HTTP/1.1\r\n\r\n"));
}

static void test_recovery_rejects_anything_that_would_ride_along() {
  TEST_ASSERT_FALSE(httpquery::isRecoveryRequest("GET /settings?export=1&authreset=1 HTTP/1.1\r\n"));
  TEST_ASSERT_FALSE(httpquery::isRecoveryRequest("GET /settings?authreset=1&user=x&pass=y HTTP/1.1\r\n"));
  TEST_ASSERT_FALSE(httpquery::isRecoveryRequest("GET /settings?factory=10 HTTP/1.1\r\n"));
  TEST_ASSERT_FALSE(httpquery::isRecoveryRequest("GET /settings?export=1 HTTP/1.1\r\nX-Note: authreset=1\r\n\r\n"));
  TEST_ASSERT_FALSE(httpquery::isRecoveryRequest("GET /settingsx?factory=1 HTTP/1.1\r\n"));
  TEST_ASSERT_FALSE(httpquery::isRecoveryRequest("POST /settings?factory=1 HTTP/1.1\r\n"));
}

static void test_tcp_extra_is_off_or_within_limits() {
  TEST_ASSERT_EQUAL_UINT16(0, tcpbudget::clampExtra(0));
  TEST_ASSERT_EQUAL_UINT16(0, tcpbudget::clampExtra(-5));
  TEST_ASSERT_EQUAL_UINT16(tcpbudget::kMinExtra, tcpbudget::clampExtra(100));
  TEST_ASSERT_EQUAL_UINT16(4096, tcpbudget::clampExtra(4096));
  TEST_ASSERT_EQUAL_UINT16(17232, tcpbudget::clampExtra(100000));
}

static void test_tcp_growth_respects_socket_count_and_heap() {
  TEST_ASSERT_TRUE(tcpbudget::mayGrow(17232, 0, 1, 90 * 1024));
  TEST_ASSERT_TRUE(tcpbudget::mayGrow(17232, 1, 2, 64 * 1024));
  TEST_ASSERT_FALSE(tcpbudget::mayGrow(0, 0, 2, 90 * 1024));
  TEST_ASSERT_FALSE(tcpbudget::mayGrow(17232, 1, 1, 90 * 1024));
  TEST_ASSERT_FALSE(tcpbudget::mayGrow(17232, 2, 2, 90 * 1024));
  TEST_ASSERT_FALSE(tcpbudget::mayGrow(17232, 0, 2, 64 * 1024 - 1));
}

static void test_send_allowance_spends_only_heap_above_the_floor() {
  // Every queued byte costs about two: lwIP's copy and the WiFi driver's.
  TEST_ASSERT_EQUAL_size_t(17 * 1024, tcpbudget::sendAllowance(tcpbudget::kHeapFloor + 34 * 1024, 0, 1));
  TEST_ASSERT_EQUAL_size_t(0, tcpbudget::sendAllowance(tcpbudget::kHeapFloor, 0, 1));
  TEST_ASSERT_EQUAL_size_t(0, tcpbudget::sendAllowance(1024, 0, 1));
}

static void test_send_allowance_never_goes_below_the_stock_window() {
  TEST_ASSERT_EQUAL_size_t(5744, tcpbudget::sendAllowance(1024, 5744, 1));
  TEST_ASSERT_EQUAL_size_t(5744, tcpbudget::sendAllowance(tcpbudget::kHeapFloor + 4096, 5744, 1));
}

static void test_send_allowance_skips_dribbles_beyond_the_stock_window() {
  // Less than a segment of headroom: a tiny send would cost a whole buffer.
  TEST_ASSERT_EQUAL_size_t(0, tcpbudget::sendAllowance(tcpbudget::kHeapFloor + 2000, 0, 1));
  TEST_ASSERT_EQUAL_size_t(300, tcpbudget::sendAllowance(tcpbudget::kHeapFloor + 2000, 300, 1));
  TEST_ASSERT_EQUAL_size_t(tcpbudget::kMss, tcpbudget::sendAllowance(tcpbudget::kHeapFloor + 2 * tcpbudget::kMss, 0, 1));
}

static void test_send_allowance_stays_stock_when_streams_share_the_heap() {
  TEST_ASSERT_EQUAL_size_t(0, tcpbudget::sendAllowance(tcpbudget::kHeapFloor + 34 * 1024, 0, 2));
  TEST_ASSERT_EQUAL_size_t(5744, tcpbudget::sendAllowance(tcpbudget::kHeapFloor + 34 * 1024, 5744, 3));
}

static bool collectSink(const uint8_t *data, size_t len, void *ctx) {
  auto *out = static_cast<std::vector<uint8_t> *>(ctx);
  out->insert(out->end(), data, data + len);
  return true;
}

static void test_header_value_is_case_insensitive_and_trimmed() {
  const char *req =
      "POST /onvif/ptz_service HTTP/1.1\r\n"
      "content-length:   123 \t\r\n"
      "SOAPAction: \"http://example.com/Move\"\r\n"
      "Authorization: Basic YWRtaW46\r\n\r\n";
  size_t n = 0;
  const char *cl = httpquery::headerValue(req, "Content-Length", &n);
  TEST_ASSERT_NOT_NULL(cl);
  TEST_ASSERT_EQUAL_size_t(3, n);
  TEST_ASSERT_EQUAL_MEMORY("123", cl, n);
  const char *sa = httpquery::headerValue(req, "soapaction", &n);
  TEST_ASSERT_NOT_NULL(sa);
  TEST_ASSERT_EQUAL_STRING_LEN("\"http://example.com/Move\"", sa, n);
  TEST_ASSERT_NULL(httpquery::headerValue(req, "X-Missing"));
}

static void test_multipart_upload_whole_and_byte_by_byte() {
  const std::string payload = std::string("BIN\x00\r\n--FAKE\r\n--BND_X", 21) + "trailing-binary-data\r\n";
  const std::string body =
      "--BND123\r\n"
      "Content-Disposition: form-data; name=\"firmware\"; filename=\"fw.bin\"\r\n"
      "Content-Type: application/octet-stream\r\n\r\n" +
      payload + "\r\n--BND123--\r\n";
  const char *ct = "multipart/form-data; boundary=\"BND123\"";

  webutil::MultipartUpload up;
  TEST_ASSERT_TRUE(up.begin(ct, strlen(ct)));
  std::vector<uint8_t> got;
  TEST_ASSERT_TRUE(up.feed(reinterpret_cast<const uint8_t *>(body.data()), body.size(), collectSink, &got));
  TEST_ASSERT_TRUE(up.finished());
  TEST_ASSERT_EQUAL_size_t(payload.size(), got.size());
  TEST_ASSERT_EQUAL_MEMORY(payload.data(), got.data(), payload.size());

  // 1-byte chunks stress split headers and split closing boundary.
  webutil::MultipartUpload slow;
  TEST_ASSERT_TRUE(slow.begin("multipart/form-data; boundary=BND123", 36));
  got.clear();
  for (char c : body) {
    const uint8_t b = static_cast<uint8_t>(c);
    TEST_ASSERT_TRUE(slow.feed(&b, 1, collectSink, &got));
  }
  TEST_ASSERT_TRUE(slow.finished());
  TEST_ASSERT_EQUAL_size_t(payload.size(), got.size());
  TEST_ASSERT_EQUAL_MEMORY(payload.data(), got.data(), payload.size());
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_header_value_is_case_insensitive_and_trimmed);
  RUN_TEST(test_multipart_upload_whole_and_byte_by_byte);
  RUN_TEST(test_send_allowance_spends_only_heap_above_the_floor);
  RUN_TEST(test_send_allowance_never_goes_below_the_stock_window);
  RUN_TEST(test_send_allowance_skips_dribbles_beyond_the_stock_window);
  RUN_TEST(test_send_allowance_stays_stock_when_streams_share_the_heap);
  RUN_TEST(test_param_reads_a_value_from_the_request_line);
  RUN_TEST(test_param_decodes_percent_escapes_and_truncates);
  RUN_TEST(test_param_requires_the_whole_key);
  RUN_TEST(test_param_ignores_headers);
  RUN_TEST(test_has_finds_a_flag_with_or_without_value);
  RUN_TEST(test_recovery_accepts_only_the_lone_parameter);
  RUN_TEST(test_recovery_rejects_anything_that_would_ride_along);
  RUN_TEST(test_tcp_extra_is_off_or_within_limits);
  RUN_TEST(test_tcp_growth_respects_socket_count_and_heap);
  return UNITY_END();
}
