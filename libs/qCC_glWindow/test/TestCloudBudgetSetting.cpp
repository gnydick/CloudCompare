// ##########################################################################
// #                                                                        #
// #                              CLOUDCOMPARE                              #
// #                                                                        #
// #  This program is free software; you can redistribute it and/or modify  #
// #  it under the terms of the GNU General Public License as published by  #
// #  the Free Software Foundation; version 2 or later of the License.      #
// #                                                                        #
// #  This program is distributed in the hope that it will be useful,       #
// #  but WITHOUT ANY WARRANTY; without even the implied warranty of        #
// #  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the          #
// #  GNU General Public License for more details.                          #
// #                                                                        #
// ##########################################################################

// From the GPU memory budget setting of clouds to the limit of the process budget (#71)
// (needs an OpenGL 2.1 compatibility context; set CC_TEST_REQUIRE_GL=1 to fail without one)
// No image is drawn, so no view is set (view rule: draw tests only).

// qCC_glWindow
#include <ccGuiParameters.h>

// qCC_db
#include <ccGLMemoryBudget.h>

// qCC_db tests
#include <GLTestHarness.h>

// Qt
#include <QTest>

class TestCloudBudgetSetting : public QObject
{
	Q_OBJECT

  private Q_SLOTS:
	// runs first: the automatic value is a process static, set by the first context
	void automaticIsUnknownBeforeAContext()
	{
		QCOMPARE(ccGui::KnownAutomaticCloudGPUBudget(), quint64(0));
		// no context, so no automatic value: the limit does not move
		const std::uint64_t before = ccCloudGLMemoryBudget().limit();
		ccGui::ApplyCloudGPUBudget(0, nullptr);
		QCOMPARE(ccCloudGLMemoryBudget().limit(), before);
		QCOMPARE(ccGui::KnownAutomaticCloudGPUBudget(), quint64(0));
		// an explicit setting needs no context
		ccGui::ApplyCloudGPUBudget(3ull << 30, nullptr);
		QCOMPARE(ccCloudGLMemoryBudget().limit(), std::uint64_t(3ull << 30));
		ccCloudGLMemoryBudget().setLimit(ccGLMemoryBudget::FallbackLimit);
	}

	void settingSetsTheLimitAndZeroMeansAutomatic()
	{
		GLTestHarness harness;
		if (!harness.create())
		{
			CC_GL_SKIP();
		}
		const std::uint64_t automatic = ccGLAutomaticBudget(harness.gl());
		QVERIFY(automatic > 0);

		ccGui::ApplyCloudGPUBudget(4ull << 30, harness.gl());
		QCOMPARE(ccCloudGLMemoryBudget().limit(), std::uint64_t(4ull << 30));

		ccGui::ApplyCloudGPUBudget(0, harness.gl());
		QCOMPARE(ccCloudGLMemoryBudget().limit(), automatic);
		QCOMPARE(ccGui::KnownAutomaticCloudGPUBudget(), quint64(automatic));

		// a lower setting makes the generation grow: the holders look again
		const std::uint64_t generation = ccCloudGLMemoryBudget().generation();
		ccGui::ApplyCloudGPUBudget(1ull << 20, harness.gl());
		QCOMPARE(ccCloudGLMemoryBudget().limit(), std::uint64_t(1ull << 20));
		QVERIFY(ccCloudGLMemoryBudget().generation() > generation);

		ccCloudGLMemoryBudget().setLimit(ccGLMemoryBudget::FallbackLimit);
	}

	void automaticIsKeptForALaterCallWithoutContext()
	{
		GLTestHarness harness;
		if (!harness.create())
		{
			CC_GL_SKIP();
		}
		ccGui::ApplyCloudGPUBudget(0, harness.gl());
		const std::uint64_t automatic = ccCloudGLMemoryBudget().limit();
		ccGui::ApplyCloudGPUBudget(2ull << 30, harness.gl());
		QCOMPARE(ccCloudGLMemoryBudget().limit(), std::uint64_t(2ull << 30));
		// automatic again with no context: the value kept from the first context
		ccGui::ApplyCloudGPUBudget(0, nullptr);
		QCOMPARE(ccCloudGLMemoryBudget().limit(), automatic);
		ccCloudGLMemoryBudget().setLimit(ccGLMemoryBudget::FallbackLimit);
	}
};

QTEST_MAIN(TestCloudBudgetSetting)

#include "TestCloudBudgetSetting.moc"
