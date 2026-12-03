#include <unity.h>

#include "LinkWatch.h"

using supervise::LinkAction;
using supervise::LinkWatch;

void setUp() {}
void tearDown() {}

constexpr uint32_t kRetry = 30000;
constexpr uint32_t kGiveUp = 300000;

static void test_connected_link_needs_nothing() {
  LinkWatch w(kRetry, kGiveUp);
  TEST_ASSERT_TRUE(w.update(true, 0) == LinkAction::kNone);
  TEST_ASSERT_TRUE(w.update(true, 10 * kGiveUp) == LinkAction::kNone);
}

static void test_outage_asks_for_a_new_association_at_each_interval() {
  LinkWatch w(kRetry, kGiveUp);
  TEST_ASSERT_TRUE(w.update(false, 1000) == LinkAction::kNone);
  TEST_ASSERT_TRUE(w.update(false, 1000 + kRetry - 1) == LinkAction::kNone);
  TEST_ASSERT_TRUE(w.update(false, 1000 + kRetry) == LinkAction::kReconnect);
  TEST_ASSERT_TRUE(w.update(false, 1001 + kRetry) == LinkAction::kNone);
  TEST_ASSERT_TRUE(w.update(false, 1000 + 2 * kRetry) == LinkAction::kReconnect);
}

static void test_long_outage_asks_for_a_restart() {
  LinkWatch w(kRetry, kGiveUp);
  w.update(false, 5000);
  TEST_ASSERT_TRUE(w.update(false, 5000 + kGiveUp - 1) != LinkAction::kRestart);
  TEST_ASSERT_TRUE(w.update(false, 5000 + kGiveUp) == LinkAction::kRestart);
}

static void test_a_recovered_link_starts_over() {
  LinkWatch w(kRetry, kGiveUp);
  w.update(false, 0);
  w.update(false, kGiveUp - 10);
  w.update(true, kGiveUp - 5);
  TEST_ASSERT_TRUE(w.update(false, kGiveUp) == LinkAction::kNone);
  TEST_ASSERT_TRUE(w.update(false, 2 * kGiveUp - 1) != LinkAction::kRestart);
}

static void test_outage_across_the_millisecond_counter_wrap() {
  LinkWatch w(kRetry, kGiveUp);
  const uint32_t start = 0xFFFFFFFFu - 10000u;
  w.update(false, start);
  TEST_ASSERT_TRUE(w.update(false, start + 20000u) == LinkAction::kNone);
  TEST_ASSERT_TRUE(w.update(false, start + kRetry) == LinkAction::kReconnect);
  TEST_ASSERT_TRUE(w.update(false, start + kGiveUp) == LinkAction::kRestart);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_connected_link_needs_nothing);
  RUN_TEST(test_outage_asks_for_a_new_association_at_each_interval);
  RUN_TEST(test_long_outage_asks_for_a_restart);
  RUN_TEST(test_a_recovered_link_starts_over);
  RUN_TEST(test_outage_across_the_millisecond_counter_wrap);
  return UNITY_END();
}
