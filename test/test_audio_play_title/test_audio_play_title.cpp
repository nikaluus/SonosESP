/**
 * Host tests for include/audio_play_title.h
 *
 *     pio test -e native
 */
#include <unity.h>
#include <string.h>
#include <string>
#include "audio_play_title.h"

using namespace audio_play;

static void expectSplit(const char* in, int number, const char* name) {
    const Title t = splitTitle(in, strlen(in));
    TEST_ASSERT_EQUAL_INT_MESSAGE(number, t.number, in);
    TEST_ASSERT_EQUAL_STRING_MESSAGE(name, std::string(t.name, t.len).c_str(), in);
}
static std::string letter(const char* s) {
    char b[5];
    firstLetter(s, strlen(s), b);
    return b;
}
static std::string bare(const char* s) { return std::string(s, withoutExtension(s, strlen(s))); }

void setUp(void) {}
void tearDown(void) {}

void test_number_in_front(void) {
    expectSplit("001 Der Zoo", 1, "Der Zoo");
    expectSplit("12 - Das Schloss", 12, "Das Schloss");
    expectSplit("03_Im Wald", 3, "Im Wald");
    expectSplit("7. Die Reise", 7, "Die Reise");
    expectSplit("Folge 12 - Das Schloss", 12, "Das Schloss");
    expectSplit("folge 5: Mond", 5, "Mond");
    expectSplit("01", 1, "");
}
void test_not_a_number(void) {
    expectSplit("Der Zoo", -1, "Der Zoo");
    expectSplit("3D Abenteuer", -1, "3D Abenteuer");
    expectSplit("20240101 Aufnahme", -1, "20240101 Aufnahme");
    expectSplit("Folge", -1, "Folge");
    expectSplit("Folge eins", -1, "Folge eins");
    expectSplit("", -1, "");
}
void test_extension(void) {
    TEST_ASSERT_EQUAL_STRING("01 Zoo", bare("01 Zoo.mp3").c_str());
    TEST_ASSERT_EQUAL_STRING("Zoo", bare("Zoo.FLAC").c_str());
    TEST_ASSERT_EQUAL_STRING("Dr. Zoo", bare("Dr. Zoo").c_str());
    TEST_ASSERT_EQUAL_STRING(".mp3", bare(".mp3").c_str());
}
void test_first_letter(void) {
    TEST_ASSERT_EQUAL_STRING("B", letter("benjamin").c_str());
    TEST_ASSERT_EQUAL_STRING("Ö", letter("Ötzi").c_str());
    TEST_ASSERT_EQUAL_STRING("", letter("").c_str());
}
void test_leaf_name(void) {
    TEST_ASSERT_EQUAL_STRING("Hoerspiele", leafName("//server/Hoerspiele"));
    TEST_ASSERT_EQUAL_STRING("Hoerspiele", leafName("\\\\server\\Hoerspiele"));
    TEST_ASSERT_EQUAL_STRING("Bibi", leafName("Bibi"));
}
void test_colour(void) {
    TEST_ASSERT_EQUAL_UINT(colourIndex("Bibi", 4, 8), colourIndex("Bibi", 4, 8));
    TEST_ASSERT_TRUE(colourIndex("Benjamin", 8, 8) < 8);
    TEST_ASSERT_EQUAL_UINT(0, colourIndex("x", 1, 0));
}

int main(int argc, char** argv) {
    (void)argc;
    (void)argv;
    UNITY_BEGIN();
    RUN_TEST(test_number_in_front);
    RUN_TEST(test_not_a_number);
    RUN_TEST(test_extension);
    RUN_TEST(test_first_letter);
    RUN_TEST(test_leaf_name);
    RUN_TEST(test_colour);
    return UNITY_END();
}
