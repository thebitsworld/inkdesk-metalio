#pragma once
// Just enough of GoogleTest to run xteink-pokemon-game's test/desk files on
// the PC without installing it (tools/host-render/test_desk.sh).
#include <cmath>
#include <cstring>
#include <functional>
#include <iostream>
#include <string>
#include <vector>

namespace mini_gtest {
struct Test {
    const char* name;
    std::function<void()> run;
};
inline std::vector<Test>& Tests() {
    static std::vector<Test> t;
    return t;
}
inline int& Failures() {
    static int n = 0;
    return n;
}
struct Reg {
    Reg(const char* name, void (*fn)()) { Tests().push_back({name, fn}); }
};
inline std::ostream& Fail(const char* file, int line, const char* what) {
    ++Failures();
    return std::cerr << "\n" << file << ":" << line << ": failed: " << what << " ";
}
} // namespace mini_gtest

#define TEST(suite, name)                                                                                 \
    static void suite##_##name##_Test();                                                                  \
    static mini_gtest::Reg suite##_##name##_reg(#suite "." #name, suite##_##name##_Test);               \
    static void suite##_##name##_Test()

#define MG_CHECK(cond, what) \
    if (cond) {              \
    } else                   \
        mini_gtest::Fail(__FILE__, __LINE__, what)
#define MG_ASSERT(cond, what)                                         \
    if (cond) {                                                       \
    } else                                                            \
        return (void)(mini_gtest::Fail(__FILE__, __LINE__, what) << "")

#define EXPECT_TRUE(c) MG_CHECK((c), #c)
#define EXPECT_FALSE(c) MG_CHECK(!(c), "!" #c)
#define EXPECT_EQ(a, b) MG_CHECK((a) == (b), #a " == " #b)
#define EXPECT_NE(a, b) MG_CHECK((a) != (b), #a " != " #b)
#define EXPECT_GE(a, b) MG_CHECK((a) >= (b), #a " >= " #b)
#define EXPECT_FLOAT_EQ(a, b) MG_CHECK(std::fabs((a) - (b)) < 1e-5f, #a " ~= " #b)
#define EXPECT_NEAR(a, b, e) MG_CHECK(std::fabs((a) - (b)) <= (e), #a " near " #b)
#define EXPECT_STREQ(a, b) MG_CHECK(std::strcmp((a), (b)) == 0, #a " == " #b) << "(\"" << (a) << "\" vs \"" << (b) << "\") "
#define ASSERT_TRUE(c) MG_ASSERT((c), #c)
#define ASSERT_EQ(a, b) MG_ASSERT((a) == (b), #a " == " #b)

inline int main_impl() {
    for (auto& t : mini_gtest::Tests()) t.run();
    std::cout << mini_gtest::Tests().size() << " tests, " << mini_gtest::Failures() << " failed checks\n";
    return mini_gtest::Failures() ? 1 : 0;
}
