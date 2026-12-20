#include <cstdio>
#include <optional>

#include <gtest/gtest.h>

#include "dxe/dxlib_runtime.h"

namespace
{

class DxLibEnvironment : public testing::Environment
{
public:
	void SetUp() override
	{
		auto runtime = dxe::DxLibRuntime::StartHidden();
		ASSERT_TRUE(runtime) << runtime.error();
		runtime_.emplace(std::move(*runtime));
	}
	void TearDown() override { runtime_.reset(); }

private:
	std::optional<dxe::DxLibRuntime> runtime_;
};

}  // namespace

int main(int argc, char** argv)
{
	testing::InitGoogleTest(&argc, argv);
	testing::AddGlobalTestEnvironment(new DxLibEnvironment);
	return RUN_ALL_TESTS();
}
