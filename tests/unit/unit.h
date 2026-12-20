// unit.h — the unit tests' whole framework: a test is a function that registers itself, a check is a comparison
// that counts. A failed check prints its place and what it compared; the run goes on to the end and ends with 1.
#pragma once
#include <cstdio>
#include <cstring>
#include <string>

struct UnitTest {
    const char* name;
    void (*run)();
    UnitTest* next;
    UnitTest(const char* name, void (*run)());
};
extern int unit_checks, unit_failed;
void unit_fail(const char* file, int line, const char* what);

// UNIT_TEST(name) { ... }: the body runs once, in the order the tests are linked.
#define UNIT_TEST(NAME) \
    static void unit_test_##NAME(); \
    static UnitTest unit_reg_##NAME(#NAME, unit_test_##NAME); \
    static void unit_test_##NAME()
#define CHECK(COND) do { unit_checks++; if (!(COND)) unit_fail(__FILE__, __LINE__, #COND); } while (0)
#define CHECK_EQ(A, B) do { unit_checks++; if (!((A) == (B))) unit_fail(__FILE__, __LINE__, #A " == " #B); } while (0)
#define CHECK_STR(A, B) do { unit_checks++; const char* a_ = (A); const char* b_ = (B); \
    if (!a_ || !b_ || strcmp(a_, b_) != 0) { unit_fail(__FILE__, __LINE__, #A " is " #B); fprintf(stderr, "      got \"%s\"\n", a_ ? a_ : "(null)"); } } while (0)
