// Add missing semicolon to test the compile_fail fixture
using FixtureTestType = int;
static_assert(sizeof(FixtureTestType)>0)  // << ';' here
