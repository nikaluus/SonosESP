/**
 * Host tests for include/cover_store.h
 *
 *     pio test -e native
 */
#include <unity.h>
#include "cover_store.h"

using namespace cover_store;

void setUp(void) {}
void tearDown(void) {}

void test_key_ignores_index_version(void) {
    const uint64_t k = keyOf("/getaa?u=x-file-cifs%3a%2f%2fnas%2fa.mp3&v=12", false, 0);
    TEST_ASSERT_TRUE(k == keyOf("/getaa?u=x-file-cifs%3a%2f%2fnas%2fa.mp3&v=7", false, 0));
    TEST_ASSERT_TRUE(keyOf("/getaa?u=a&amp;v=1", false, 0) == keyOf("/getaa?u=a&amp;v=22", false, 0));
    TEST_ASSERT_FALSE(k == keyOf("/getaa?u=x-file-cifs%3a%2f%2fnas%2fb.mp3&v=12", false, 0));
    // What follows the version still counts, and so does a name that only ends in "v=".
    TEST_ASSERT_FALSE(keyOf("/g?u=a&v=1&s=1", false, 0) == keyOf("/g?u=a&v=1&s=2", false, 0));
    TEST_ASSERT_FALSE(keyOf("/g?uv=1", false, 0) == keyOf("/g?uv=2", false, 0));
}
void test_key_folder_and_epoch(void) {
    TEST_ASSERT_FALSE(keyOf("S://nas/a", true, 0) == keyOf("S://nas/a", false, 0));
    TEST_ASSERT_FALSE(keyOf("S://nas/a", true, 0) == keyOf("S://nas/a", true, 1));
    // A folder's name is taken whole.
    TEST_ASSERT_FALSE(keyOf("S://nas/a&amp;v=1", true, 0) == keyOf("S://nas/a&amp;v=2", true, 0));
}
void test_damage_is_seen(void) {
    uint8_t jpeg[100];
    for (int i = 0; i < 100; i++) jpeg[i] = (uint8_t)i;
    SlotHead s = { MAGIC, 5, 77, 0, 100, 208 };
    s.sum = sumOf(s, jpeg);
    TEST_ASSERT_TRUE(plausible(s) && sumOf(s, jpeg) == s.sum);
    jpeg[99] ^= 1;
    TEST_ASSERT_FALSE(sumOf(s, jpeg) == s.sum);
    jpeg[99] ^= 1;
    s.seq++;
    TEST_ASSERT_FALSE(sumOf(s, jpeg) == s.sum);

    SlotHead erased;
    memset(&erased, 0xFF, sizeof(erased));
    TEST_ASSERT_FALSE(plausible(erased));
    s.len = ROOM + 1;
    TEST_ASSERT_FALSE(plausible(s));
}
void test_sectors(void) {
    TEST_ASSERT_EQUAL_UINT32(1, sectorsOf(1));
    TEST_ASSERT_EQUAL_UINT32(1, sectorsOf(SECTOR - sizeof(SlotHead)));
    TEST_ASSERT_EQUAL_UINT32(2, sectorsOf(SECTOR - sizeof(SlotHead) + 1));
    TEST_ASSERT_EQUAL_UINT32(3, sectorsOf(ROOM));
}
void test_ring(void) {
    Entry e[3] = {};
    uint32_t seq = 0;
    for (int i = 0; i < 7; i++) {
        const int at = nextSlot(e, 3, &seq);
        TEST_ASSERT_EQUAL_INT(i % 3, at);
        TEST_ASSERT_EQUAL_UINT32(i + 1, seq);
        e[at] = { (uint64_t)(100 + i), seq };
    }
    TEST_ASSERT_EQUAL_INT(-1, find(e, 3, 103));   // pushed out
    TEST_ASSERT_EQUAL_INT(1, find(e, 3, 104));
    TEST_ASSERT_EQUAL_INT(0, find(e, 3, 106));
    TEST_ASSERT_EQUAL_INT(-1, find(e, 3, 0));     // an empty slot is no match
}
void test_newest_copy_wins(void) {
    const Entry e[3] = { { 9, 4 }, { 9, 6 }, { 8, 5 } };
    TEST_ASSERT_EQUAL_INT(1, find(e, 3, 9));
}

int main(int argc, char** argv) {
    (void)argc;
    (void)argv;
    UNITY_BEGIN();
    RUN_TEST(test_key_ignores_index_version);
    RUN_TEST(test_key_folder_and_epoch);
    RUN_TEST(test_damage_is_seen);
    RUN_TEST(test_sectors);
    RUN_TEST(test_ring);
    RUN_TEST(test_newest_copy_wins);
    return UNITY_END();
}
