#include <cstdint>

struct LuantiPs3ToolchainSmokeTest {
	std::uint32_t marker;
	std::uint32_t (*sum)(std::uint32_t, std::uint32_t);
};

static std::uint32_t add_values(std::uint32_t a, std::uint32_t b)
{
	return a + b;
}

extern "C" std::uint32_t luanti_ps3_toolchain_smoke_test()
{
	const LuantiPs3ToolchainSmokeTest test{0x505333U, &add_values};
	return test.sum(test.marker, 1U);
}
