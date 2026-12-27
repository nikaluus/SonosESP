/**
 * Host tests for include/kids_pin.h
 *
 *     pio test -e native
 */
#include <unity.h>
#include "kids_pin.h"

using namespace kids_pin;

void setUp(void) {}
void tearDown(void) {}

void test_entry(void) {
    Entry e;
    TEST_ASSERT_FALSE(e.push(0));
    TEST_ASSERT_FALSE(e.push(0));
    TEST_ASSERT_FALSE(e.push(9));
    e.pop();
    TEST_ASSERT_FALSE(e.push(4));
    TEST_ASSERT_TRUE(e.push(2));
    TEST_ASSERT_EQUAL_INT(42, e.value);     // 0042: leading zeros count as digits
    TEST_ASSERT_FALSE(e.push(1));           // full
    TEST_ASSERT_EQUAL_INT(42, e.value);
    e.clear();
    e.pop();
    TEST_ASSERT_EQUAL_INT(0, e.n);
}
void test_pause_after_five(void) {
    Gate g;
    for (int i = 0; i < 4; i++) TEST_ASSERT_FALSE(g.attempt(1, 2, 1000));
    TEST_ASSERT_EQUAL_UINT32(0, g.left(1000));
    TEST_ASSERT_FALSE(g.attempt(1, 2, 1000));
    TEST_ASSERT_EQUAL_UINT32(PAUSE_MS, g.left(1000));
    TEST_ASSERT_FALSE(g.attempt(2, 2, 2000));            // right, but too early
    TEST_ASSERT_TRUE(g.attempt(2, 2, 1000 + PAUSE_MS));
    TEST_ASSERT_EQUAL_INT(0, g.fails);
}
void test_pause_grows_and_stops_growing(void) {
    Gate g;
    uint32_t now = 0, longest = 0;
    for (int i = 0; i < 100; i++) {
        g.attempt(1, 2, now);
        const uint32_t w = g.left(now);
        TEST_ASSERT_TRUE(w == 0 || w >= longest);
        if (w > longest) longest = w;
        now += w;
    }
    TEST_ASSERT_EQUAL_UINT32(PAUSE_MS * PAUSES, longest);
}
void test_clock_wrap(void) {
    Gate g;
    const uint32_t now = 0xFFFFFF00u;
    for (int i = 0; i < 5; i++) g.attempt(1, 2, now);
    TEST_ASSERT_EQUAL_UINT32(PAUSE_MS - 0x200, g.left(now + 0x200));
    TEST_ASSERT_EQUAL_UINT32(0, g.left(now + PAUSE_MS));
}

int main(int argc, char** argv) {
    (void)argc;
    (void)argv;
    UNITY_BEGIN();
    RUN_TEST(test_entry);
    RUN_TEST(test_pause_after_five);
    RUN_TEST(test_pause_grows_and_stops_growing);
    RUN_TEST(test_clock_wrap);
    return UNITY_END();
}
