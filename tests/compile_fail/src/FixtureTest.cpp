/**
 * @file FixtureTest.cpp
 * @brief Negative compile fixture: the fixture itself is deliberately broken.
 *
 * @details The trailing comment points at the missing semicolon after the
 *          static_assert. The file must not compile. It is the control case:
 *          when the overall build must fail, this is the file that fails.
 *          Do not "fix" the semicolon - that would remove the expected failure.
 */

// Add missing semicolon to test the compile_fail fixture
using FixtureTestType = int;
static_assert(sizeof(FixtureTestType)>0)  // << ';' here
