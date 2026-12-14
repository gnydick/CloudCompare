// ##########################################################################
// #                                                                        #
// #                               QCC_DB                                   #
// #                                                                        #
// #  This program is free software; you can redistribute it and/or modify  #
// #  it under the terms of the GNU Library General Public License as       #
// #  published by the Free Software Foundation; version 2 or later of the  #
// #  License.                                                              #
// #                                                                        #
// #  This program is distributed in the hope that it will be useful,       #
// #  but WITHOUT ANY WARRANTY; without even the implied warranty of        #
// #  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the          #
// #  GNU General Public License for more details.                          #
// #                                                                        #
// ##########################################################################

// qCC_db
#include <ccColorScale.h>
#include <ccGenericGLDisplay.h>
#include <ccObject.h>
#include <ccPointCloud.h>
#include <ccScalarField.h>

// Local
#include "StampTestHelpers.h"
#include "StubDisplay.h"

// Qt
#include <QObject>
#include <QTemporaryFile>
#include <QTest>

// System
#include <cstdint>
#include <utility>

namespace
{
	using StampTestHelpers::FillCloud;

	//! Cloud that opens two protected touch sites to the test
	class TestCloud : public ccPointCloud
	{
	  public:
		using ccPointCloud::ccPointCloud;
		using ccPointCloud::notifyGeometryUpdate;
		using ccPointCloud::swapPoints;
	};

	//! Scalar field with 4 values
	/** \return false if the allocation fails (the caller asserts it)
	 **/
	bool FillSF(ccScalarField& sf)
	{
		if (!sf.resizeSafe(4))
		{
			return false;
		}
		for (int i = 0; i < 4; ++i)
		{
			sf.setValue(i, static_cast<ScalarType>(i));
		}
		sf.computeMinAndMax();
		return true;
	}

	//! Color scale with 3 steps
	ccColorScale::Shared MakeScale()
	{
		ccColorScale::Shared scale = ccColorScale::Create("test");
		scale->insert(ccColorScaleElement(0.0, Qt::blue), false);
		scale->insert(ccColorScaleElement(0.5, Qt::green), false);
		scale->insert(ccColorScaleElement(1.0, Qt::red), true);
		return scale;
	}

	enum class CloudAction
	{
		PointsHaveChanged,
		ColorsHaveChanged,
		NormalsHaveChanged,
		NotifyGeometryUpdate,
		Translate,
		ScalePositive,
		ScaleNegativeWithNormals,
		Append,
		UnallocateNorms,
		UnallocateColors,
		SwapPoints,
		FromFile,
		SetDisplay,
		RemoveFromDisplay,
	};

	enum class SFAction
	{
		SetColorScale,
		SetColorRampSteps,
		ComputeMinAndMax,
		SetMinDisplayed,
		SetMaxDisplayed,
		SetSaturationStart,
		SetSaturationStop,
		SetLogScale,
		SetSymmetricalScale,
		ShowNaNValuesInGrey,
		AlwaysShowZero,
		FromFile,
		SetValue,
		ClearModificationFlag,
	};

	enum class ScaleAction
	{
		Update,
		Insert,
		Clear,
		Remove,
		SetAbsolute,
		SetRelative,
	};

	//! One access to the visibility table of a cloud
	enum class VisibilityAction
	{
		ResetVisibilityArray,
		InvertVisibilityArray,
		UnallocateVisibilityArray,
		NonConstGetter,
		SwapPoints,
		Clear,
		FromFile,
		ConstGetter,
		IsInstantiated,
	};
} // namespace

Q_DECLARE_METATYPE(CloudAction)
Q_DECLARE_METATYPE(SFAction)
Q_DECLARE_METATYPE(ScaleAction)
Q_DECLARE_METATYPE(VisibilityAction)

class TestSourceStamps : public QObject
{
	Q_OBJECT

  private Q_SLOTS:
	void cloud_data()
	{
		QTest::addColumn<CloudAction>("action");
		QTest::addColumn<bool>("points");
		QTest::addColumn<bool>("colors");
		QTest::addColumn<bool>("normals");

		// one stamp
		QTest::newRow("pointsHaveChanged") << CloudAction::PointsHaveChanged << true << false << false;
		QTest::newRow("colorsHaveChanged") << CloudAction::ColorsHaveChanged << false << true << false;
		QTest::newRow("normalsHaveChanged") << CloudAction::NormalsHaveChanged << false << false << true;
		QTest::newRow("notifyGeometryUpdate") << CloudAction::NotifyGeometryUpdate << true << false << false;
		QTest::newRow("translate") << CloudAction::Translate << true << false << false;
		QTest::newRow("scale positive factors") << CloudAction::ScalePositive << true << false << false;
		// two stamps
		QTest::newRow("negative factor with normals") << CloudAction::ScaleNegativeWithNormals << true << false << true;
		// all three stamps
		QTest::newRow("append") << CloudAction::Append << true << true << true;
		QTest::newRow("unallocateNorms") << CloudAction::UnallocateNorms << true << true << true;
		QTest::newRow("unallocateColors") << CloudAction::UnallocateColors << true << true << true;
		QTest::newRow("swapPoints") << CloudAction::SwapPoints << true << true << true;
		QTest::newRow("cloud fromFile round trip") << CloudAction::FromFile << true << true << true;
		// no stamp
		QTest::newRow("setDisplay") << CloudAction::SetDisplay << false << false << false;
		QTest::newRow("removeFromDisplay") << CloudAction::RemoveFromDisplay << false << false << false;
	}

	void cloud()
	{
		QFETCH(CloudAction, action);
		QFETCH(bool, points);
		QFETCH(bool, colors);
		QFETCH(bool, normals);

		// the displays outlive the clouds that point to them
		StubDisplay displayA;
		StubDisplay displayB;
		TestCloud   cloud("cloud");
		QVERIFY(FillCloud(cloud));
		TestCloud target("target");

		// precondition of the display rows: the cloud has a display
		if (action == CloudAction::SetDisplay || action == CloudAction::RemoveFromDisplay)
		{
			cloud.setDisplay(&displayA);
			QCOMPARE(cloud.getDisplay(), static_cast<ccGenericGLDisplay*>(&displayA));
		}

		// the round trip writes 'cloud' and reads it into 'target'
		QTemporaryFile file;
		if (action == CloudAction::FromFile)
		{
			QVERIFY(file.open());
			QVERIFY(cloud.toFile(file, StampTestHelpers::FileVersion()));
			QVERIFY(file.seek(0));
			QCOMPARE(ccObject::ReadClassIDFromFile(file, StampTestHelpers::FileVersion()), cloud.getClassID());
		}
		TestCloud& subject = (action == CloudAction::FromFile ? target : cloud);

		const std::uint64_t pointsBefore  = subject.pointsStamp().current();
		const std::uint64_t colorsBefore  = subject.colorsStamp().current();
		const std::uint64_t normalsBefore = subject.normalsStamp().current();

		switch (action)
		{
		case CloudAction::PointsHaveChanged:
			cloud.pointsHaveChanged();
			break;
		case CloudAction::ColorsHaveChanged:
			cloud.colorsHaveChanged();
			break;
		case CloudAction::NormalsHaveChanged:
			cloud.normalsHaveChanged();
			break;
		case CloudAction::NotifyGeometryUpdate:
			cloud.notifyGeometryUpdate();
			break;
		case CloudAction::Translate:
			cloud.translate(CCVector3(1, 2, 3));
			break;
		case CloudAction::ScalePositive:
			QVERIFY(cloud.hasNormals());
			cloud.scale(2, 3, 4);
			break;
		case CloudAction::ScaleNegativeWithNormals:
			QVERIFY(cloud.hasNormals());
			cloud.scale(-1, 1, 1);
			break;
		case CloudAction::Append:
		{
			ccPointCloud added("added");
			QVERIFY(FillCloud(added));
			cloud.append(&added, cloud.size());
			QCOMPARE(cloud.size(), 8u);
			break;
		}
		case CloudAction::UnallocateNorms:
			QVERIFY(cloud.hasNormals());
			cloud.unallocateNorms();
			QVERIFY(!cloud.hasNormals());
			break;
		case CloudAction::UnallocateColors:
			QVERIFY(cloud.hasColors());
			cloud.unallocateColors();
			QVERIFY(!cloud.hasColors());
			break;
		case CloudAction::SwapPoints:
			cloud.swapPoints(0, 1);
			break;
		case CloudAction::FromFile:
		{
			ccSerializableObject::LoadingContext context(StampTestHelpers::FileVersion(), StampTestHelpers::FileFlags());
			QVERIFY(target.fromFile(file, context));
			QCOMPARE(target.size(), 4u);
			break;
		}
		case CloudAction::SetDisplay:
			cloud.setDisplay(&displayB);
			QCOMPARE(cloud.getDisplay(), static_cast<ccGenericGLDisplay*>(&displayB));
			break;
		case CloudAction::RemoveFromDisplay:
			cloud.removeFromDisplay(&displayA);
			break;
		}

		QCOMPARE(subject.pointsStamp().current() != pointsBefore, points);
		QCOMPARE(subject.colorsStamp().current() != colorsBefore, colors);
		QCOMPARE(subject.normalsStamp().current() != normalsBefore, normals);

		// no dangling display in the cloud destructor
		cloud.setDisplay(nullptr);
	}

	void visibilityWritersTouchStamp_data()
	{
		QTest::addColumn<VisibilityAction>("action");
		QTest::addColumn<bool>("changes");

		// writers
		QTest::newRow("resetVisibilityArray") << VisibilityAction::ResetVisibilityArray << true;
		QTest::newRow("invertVisibilityArray") << VisibilityAction::InvertVisibilityArray << true;
		QTest::newRow("unallocateVisibilityArray") << VisibilityAction::UnallocateVisibilityArray << true;
		QTest::newRow("non-const getTheVisibilityArray") << VisibilityAction::NonConstGetter << true;
		QTest::newRow("swapPoints (touchAllStamps)") << VisibilityAction::SwapPoints << true;
		QTest::newRow("clear") << VisibilityAction::Clear << true;
		QTest::newRow("fromFile (round trip)") << VisibilityAction::FromFile << true;
		// readers
		QTest::newRow("const getTheVisibilityArray") << VisibilityAction::ConstGetter << false;
		QTest::newRow("isVisibilityTableInstantiated") << VisibilityAction::IsInstantiated << false;
	}

	void visibilityWritersTouchStamp()
	{
		QFETCH(VisibilityAction, action);
		QFETCH(bool, changes);

		TestCloud cloud("cloud");
		QVERIFY(FillCloud(cloud));
		QVERIFY(cloud.resetVisibilityArray());
		cloud.getTheVisibilityArray()[1] = CCCoreLib::POINT_HIDDEN;
		TestCloud target("target");

		// the round trip writes 'cloud' and reads it into 'target'
		QTemporaryFile file;
		if (action == VisibilityAction::FromFile)
		{
			QVERIFY(file.open());
			QVERIFY(cloud.toFile(file, StampTestHelpers::FileVersion()));
			QVERIFY(file.seek(0));
			QCOMPARE(ccObject::ReadClassIDFromFile(file, StampTestHelpers::FileVersion()), cloud.getClassID());
		}
		TestCloud& subject = (action == VisibilityAction::FromFile ? target : cloud);

		const std::uint64_t before = subject.visibilityStamp().current();

		switch (action)
		{
		case VisibilityAction::ResetVisibilityArray:
			QVERIFY(cloud.resetVisibilityArray());
			QCOMPARE(std::as_const(cloud).getTheVisibilityArray()[1], CCCoreLib::POINT_VISIBLE);
			break;
		case VisibilityAction::InvertVisibilityArray:
			cloud.invertVisibilityArray();
			QCOMPARE(std::as_const(cloud).getTheVisibilityArray()[1], CCCoreLib::POINT_VISIBLE);
			break;
		case VisibilityAction::UnallocateVisibilityArray:
			cloud.unallocateVisibilityArray();
			QVERIFY(!cloud.isVisibilityTableInstantiated());
			break;
		case VisibilityAction::NonConstGetter:
			cloud.getTheVisibilityArray()[2] = CCCoreLib::POINT_HIDDEN;
			break;
		case VisibilityAction::SwapPoints:
			cloud.swapPoints(0, 1);
			break;
		case VisibilityAction::Clear:
			cloud.clear();
			QVERIFY(!cloud.isVisibilityTableInstantiated());
			break;
		case VisibilityAction::FromFile:
		{
			ccSerializableObject::LoadingContext context(StampTestHelpers::FileVersion(), StampTestHelpers::FileFlags());
			QVERIFY(target.fromFile(file, context));
			QCOMPARE(std::as_const(target).getTheVisibilityArray().size(), static_cast<size_t>(4));
			QCOMPARE(std::as_const(target).getTheVisibilityArray()[1], CCCoreLib::POINT_HIDDEN);
			break;
		}
		case VisibilityAction::ConstGetter:
			QCOMPARE(std::as_const(cloud).getTheVisibilityArray()[1], CCCoreLib::POINT_HIDDEN);
			break;
		case VisibilityAction::IsInstantiated:
			QVERIFY(cloud.isVisibilityTableInstantiated());
			break;
		}

		QCOMPARE(subject.visibilityStamp().current() != before, changes);
	}

	void scalarField_data()
	{
		QTest::addColumn<SFAction>("action");
		QTest::addColumn<bool>("changes");
		// #227: the values stamp moves on the notice of a values change only (no display parameter moves it)
		QTest::addColumn<bool>("valuesChange");

		QTest::newRow("setColorScale (new scale)") << SFAction::SetColorScale << true << false;
		QTest::newRow("setColorRampSteps") << SFAction::SetColorRampSteps << true << false;
		QTest::newRow("computeMinAndMax") << SFAction::ComputeMinAndMax << true << true;
		QTest::newRow("setMinDisplayed") << SFAction::SetMinDisplayed << true << false;
		QTest::newRow("setMaxDisplayed") << SFAction::SetMaxDisplayed << true << false;
		QTest::newRow("setSaturationStart") << SFAction::SetSaturationStart << true << false;
		QTest::newRow("setSaturationStop") << SFAction::SetSaturationStop << true << false;
		QTest::newRow("setLogScale") << SFAction::SetLogScale << true << false;
		QTest::newRow("setSymmetricalScale") << SFAction::SetSymmetricalScale << true << false;
		QTest::newRow("showNaNValuesInGrey") << SFAction::ShowNaNValuesInGrey << true << false;
		QTest::newRow("alwaysShowZero") << SFAction::AlwaysShowZero << true << false;
		QTest::newRow("fromFile (round trip)") << SFAction::FromFile << true << true;
		QTest::newRow("setValue alone") << SFAction::SetValue << false << false;
		QTest::newRow("setModificationFlag(false)") << SFAction::ClearModificationFlag << false << false;
	}

	void scalarField()
	{
		QFETCH(SFAction, action);
		QFETCH(bool, changes);
		QFETCH(bool, valuesChange);

		ccScalarField sf("sf");
		QVERIFY(FillSF(sf));
		ccScalarField target("target");

		// the round trip writes 'sf' and reads it into 'target'
		QTemporaryFile file;
		if (action == SFAction::FromFile)
		{
			QVERIFY(file.open());
			QVERIFY(sf.toFile(file, StampTestHelpers::FileVersion()));
			QVERIFY(file.seek(0));
		}
		ccScalarField& subject = (action == SFAction::FromFile ? target : sf);

		const std::uint64_t before       = subject.changeStamp().current();
		const std::uint64_t valuesBefore = subject.valuesStamp().current();

		switch (action)
		{
		case SFAction::SetColorScale:
		{
			ccColorScale::Shared scale = MakeScale();
			QVERIFY(sf.getColorScale() != scale);
			sf.setColorScale(scale);
			break;
		}
		case SFAction::SetColorRampSteps:
			sf.setColorRampSteps(16);
			break;
		case SFAction::ComputeMinAndMax:
			sf.computeMinAndMax();
			break;
		case SFAction::SetMinDisplayed:
			sf.setMinDisplayed(1);
			break;
		case SFAction::SetMaxDisplayed:
			sf.setMaxDisplayed(2);
			break;
		case SFAction::SetSaturationStart:
			sf.setSaturationStart(1);
			break;
		case SFAction::SetSaturationStop:
			sf.setSaturationStop(2);
			break;
		case SFAction::SetLogScale:
			QVERIFY(!sf.logScale());
			sf.setLogScale(true);
			break;
		case SFAction::SetSymmetricalScale:
			QVERIFY(!sf.symmetricalScale());
			sf.setSymmetricalScale(true);
			break;
		case SFAction::ShowNaNValuesInGrey:
			sf.showNaNValuesInGrey(false);
			break;
		case SFAction::AlwaysShowZero:
			sf.alwaysShowZero(true);
			break;
		case SFAction::FromFile:
		{
			ccSerializableObject::LoadingContext context(StampTestHelpers::FileVersion(), StampTestHelpers::FileFlags());
			QVERIFY(target.fromFile(file, context));
			QCOMPARE(target.currentSize(), 4u);
			break;
		}
		case SFAction::SetValue:
			sf.setValue(0, 42);
			QCOMPARE(sf.getValue(0), static_cast<ScalarType>(42));
			break;
		case SFAction::ClearModificationFlag:
			sf.setModificationFlag(false);
			QVERIFY(!sf.getModificationFlag());
			break;
		}

		QCOMPARE(subject.changeStamp().current() != before, changes);
		QCOMPARE(subject.valuesStamp().current() != valuesBefore, valuesChange);
	}

	void copyTakesANewValue()
	{
		ccScalarField a("a");
		QVERIFY(FillSF(a));
		ccScalarField b(a);
		QVERIFY(b.changeStamp().current() != a.changeStamp().current());
		QVERIFY(b.valuesStamp().current() != a.valuesStamp().current());
	}

	void colorScale_data()
	{
		QTest::addColumn<ScaleAction>("action");

		QTest::newRow("update") << ScaleAction::Update;
		QTest::newRow("insert") << ScaleAction::Insert;
		QTest::newRow("clear") << ScaleAction::Clear;
		QTest::newRow("remove") << ScaleAction::Remove;
		QTest::newRow("setAbsolute") << ScaleAction::SetAbsolute;
		QTest::newRow("setRelative") << ScaleAction::SetRelative;
	}

	void colorScale()
	{
		QFETCH(ScaleAction, action);

		ccColorScale::Shared scale = MakeScale();
		QVERIFY(!scale->isReadOnly());
		QCOMPARE(scale->stepCount(), 3);

		const std::uint64_t before = scale->changeStamp().current();

		switch (action)
		{
		case ScaleAction::Update:
			scale->update();
			break;
		case ScaleAction::Insert:
			scale->insert(ccColorScaleElement(0.25, Qt::yellow), false);
			QCOMPARE(scale->stepCount(), 4);
			break;
		case ScaleAction::Clear:
			scale->clear();
			QCOMPARE(scale->stepCount(), 0);
			break;
		case ScaleAction::Remove:
			scale->remove(1, false);
			QCOMPARE(scale->stepCount(), 2);
			break;
		case ScaleAction::SetAbsolute:
			scale->setAbsolute(0.0, 10.0);
			QVERIFY(!scale->isRelative());
			break;
		case ScaleAction::SetRelative:
			scale->setRelative();
			QVERIFY(scale->isRelative());
			break;
		}

		QVERIFY(scale->changeStamp().current() != before);
	}

	void twoNewSourcesDiffer()
	{
		ccPointCloud cloudA("a");
		ccPointCloud cloudB("b");
		QVERIFY(cloudA.pointsStamp().current() != cloudB.pointsStamp().current());
		QVERIFY(cloudA.colorsStamp().current() != cloudB.colorsStamp().current());
		QVERIFY(cloudA.normalsStamp().current() != cloudB.normalsStamp().current());

		ccScalarField sfA("a");
		ccScalarField sfB("b");
		QVERIFY(sfA.changeStamp().current() != sfB.changeStamp().current());

		ccColorScale::Shared scaleA = ccColorScale::Create("a");
		ccColorScale::Shared scaleB = ccColorScale::Create("b");
		QVERIFY(scaleA->changeStamp().current() != scaleB->changeStamp().current());
	}
};

QTEST_MAIN(TestSourceStamps)
#include "TestSourceStamps.moc"
