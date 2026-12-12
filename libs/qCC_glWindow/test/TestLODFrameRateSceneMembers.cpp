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

// The scene of the LOD frame-rate test has each data member of the classes of its objects (#264); no GL

// qCC_glWindow
#include <ccLODFrameRateTestObjectState.h>

// qCC_db
#include <ccHObject.h>
#include <ccPointCloud.h>
#include <ccScalarField.h>
#include <ccStateSnapshot.h>

// tests
#include <HeaderDataMembers.h>
#include <TestControl.h>

// Qt
#include <QElapsedTimer>
#include <QFile>
#include <QTest>

// System
#include <algorithm>
#include <memory>
#include <vector>

namespace
{
	//! The text of the header of a class of qCC_db (a null string: no such file)
	QString HeaderOf(const QString& className)
	{
		QFile file(QString(CC_QCC_DB_INCLUDE_DIR) + "/" + className + ".h");
		if (!file.open(QIODevice::ReadOnly))
		{
			return {};
		}
		return QString::fromUtf8(file.readAll());
	}

	//! The header text that a test reads for a class
	/** Control (TestLODFrameRateSceneMembersOneMoreFlagControl): the look-alike of ccDrawableObject with one more
	    display flag, a 'bool' next to the others (it does not change the size of the class). **/
	QString HeaderTextOf(const QString& className)
	{
		QString text = HeaderOf(className);
		if (TestControl::Is("one-more-flag") && className == "ccDrawableObject")
		{
			text.replace("bool m_sfDisplayed;", "bool m_sfDisplayed;\n\tbool m_oneMoreFlag;");
		}
		return text;
	}

	//! The names of 'names' that are not in 'others'
	QStringList NotIn(const QStringList& names, const QStringList& others)
	{
		QStringList result;
		for (const QString& name : names)
		{
			if (!others.contains(name))
			{
				result << name;
			}
		}
		return result;
	}

	//! A cloud of 'count' points with colours, normals and a displayed scalar field
	std::unique_ptr<ccPointCloud> DataCloud(const QString& name, unsigned count)
	{
		std::unique_ptr<ccPointCloud> cloud(new ccPointCloud(name));
		ccScalarField::Shared         sf = std::make_shared<ccScalarField>("sf");
		if (!cloud->reserve(count) || !cloud->reserveTheRGBTable() || !cloud->reserveTheNormsTable())
		{
			return {};
		}
		for (unsigned i = 0; i < count; ++i)
		{
			cloud->addPoint(CCVector3(static_cast<PointCoordinateType>(i), 0, 0));
			cloud->addColor(ccColor::Rgba(255, 0, 0, 255));
			cloud->addNorm(CCVector3(0, 0, 1));
			sf->addElement(static_cast<ScalarType>(i));
		}
		sf->computeMinAndMax();
		cloud->setCurrentDisplayedScalarField(cloud->addScalarField(sf));
		cloud->showColors(true);
		cloud->showSF(true);
		return cloud;
	}

	ccStateSnapshot SceneOf(const ccHObject& root)
	{
		ccStateSnapshot scene;
		ccLODFrameRateTestObjectState::AddTo(scene, root);
		return scene;
	}
} // namespace

class TestLODFrameRateSceneMembers : public QObject
{
	Q_OBJECT

  private Q_SLOTS:
	//! The scan of a header text gives the data members of the class, and nothing else
	/** The expected names come from the text below. **/
	void scanGivesTheDataMembersOfAClass()
	{
		const QString text = R"(
class Other; // bool m_inAComment;
class EXPORT Other2
{
	bool m_ofAnotherClass;
};
/* class Sample { bool m_inABlockComment; }; */
class EXPORT Sample : public Base
    , public Other
{
	Q_OBJECT
  public:
	Sample();
	Sample(const Sample& s) : m_a(s.m_a) {}
	virtual ~Sample() = default;
	virtual void draw(CONTEXT& context) = 0;
	inline virtual bool isA() const
	{
		bool m_local = m_a;
		return m_local;
	}
	bool operator==(const Sample& other) const;
	void withDefault(bool state = true);
	struct Nested
	{
		bool m_ofNested = false;
	};
	enum Kind { A, B };
	using Shared = QSharedPointer<Nested>;
	static bool s_static;
	inline static int m_staticMember = 0;
	friend class Other;

  protected: // members
	//! bool m_inALineComment;
	bool m_a;
	mutable ccChangeStamp m_b;
	std::map<ccHObject*, int> m_c;
	std::function<void()> m_d;
	Kind m_e = Kind::A;
	unsigned m_f{0};
	float m_g[4];
	bool m_h : 1;
	int m_i, m_j;
	const char* m_k = "bool m_inAString;";
	std::vector<Nested::Shared> m_l;
	Nested* m_m;

  private:
	unsigned noPrefix;
};
)";
		// Control (TestLODFrameRateSceneMembersScanControl): the text has one more member than the expected names
		const QString sample = TestControl::Is("text-with-one-more-member") ? QString(text).replace("bool m_a;", "bool m_a;\n\tbool m_oneMore;") : text;
		bool          defined = false;
		QVERIFY2(HeaderDataMembers::Of(sample, "Sample", &defined) == QStringList({"m_a", "m_b", "m_c", "m_d", "m_e", "m_f", "m_g", "m_h", "m_i", "m_j", "m_k", "m_l", "m_m", "noPrefix"}),
		         qPrintable("the scan of 'Sample' gives other names than the data members of the text: " + HeaderDataMembers::Of(sample, "Sample").join(", ")));
		QVERIFY(defined);
		QCOMPARE(HeaderDataMembers::Of(text, "Other2", &defined), QStringList({"m_ofAnotherClass"}));
		QVERIFY(defined);
		// a declaration with no body is no definition
		QCOMPARE(HeaderDataMembers::Of(text, "Other", &defined), QStringList());
		QVERIFY(!defined);
	}

	//! The classes that the scene has a list for: the classes of a cloud, from its own class up to the first classes of qCC_db
	/** Control (TestLODFrameRateSceneMembersClassWithNoListControl): one more row, a class that the scene has no
	    list for (a mesh: the scene holds the state of its base classes only). **/
	void eachDataMemberOfAClassIsInItsList_data()
	{
		QTest::addColumn<QString>("className");
		for (const char* className : {"ccObject", "ccDrawableObject", "ccHObject", "ccShiftedObject", "ccGenericPointCloud", "ccPointCloud"})
		{
			QTest::newRow(className) << QString(className);
		}
		if (TestControl::Is("class-with-no-list"))
		{
			QTest::newRow("ccMesh") << QString("ccMesh");
		}
	}

	//! Each data member that the header of a listed class declares is in the list of the scene, and the list has no other name (#264)
	/** A member with no entry is a state that the scene does not read: a change of it does not cancel the test.
	    The compile checks of the list of ccDrawableObject do not see a new member that keeps the size of the class;
	    this test reads the text of the header.
	**/
	void eachDataMemberOfAClassIsInItsList()
	{
		QFETCH(QString, className);
		bool              defined  = false;
		const QStringList declared = HeaderDataMembers::Of(HeaderTextOf(className), className, &defined);
		const QStringList listed   = ccLODFrameRateTestObjectState::ListedMembers(className);
		QVERIFY2(ccLODFrameRateTestObjectState::ListedClasses().contains(className), qPrintable("the scene of the LOD frame-rate test has no list of data members for " + className));
		QVERIFY2(defined, qPrintable("no definition of the class in " + QString(CC_QCC_DB_INCLUDE_DIR) + "/" + className + ".h"));
		QVERIFY2(!declared.isEmpty(), "the scan found no data member: the test proves nothing");

		const QStringList notListed = NotIn(declared, listed);
		QVERIFY2(notListed.isEmpty(),
		         qPrintable(QString("data member(s) of %1 with no entry in the list of the scene of the LOD frame-rate test (ccLODFrameRateTestObjectState.cpp): %2").arg(className, notListed.join(", "))));
		const QStringList notDeclared = NotIn(listed, declared);
		QVERIFY2(notDeclared.isEmpty(),
		         qPrintable(QString("the list of %1 has name(s) that the class does not declare: %2").arg(className, notDeclared.join(", "))));
		// the order of the class (the compile check of the size reads the list in this order)
		QCOMPARE(listed, declared);
	}

	//! Two reads of the same state give the same scene: the read of a change stamp is no change
	/** Control (TestLODFrameRateSceneMembersTouchingReadControl): the look-alike of a read that touches a stamp
	    (a notice of new points between the two reads). **/
	void sameStateGivesTheSameScene()
	{
		ccHObject     root("root");
		ccPointCloud* cloud = DataCloud("cloud", 100).release();
		QVERIFY(cloud);
		root.addChild(cloud);

		const ccStateSnapshot first = SceneOf(root);
		if (TestControl::Is("read-that-touches-a-stamp"))
		{
			cloud->pointsHaveChanged();
		}
		QVERIFY2(first == SceneOf(root), "a second read of the same state gives another scene");
		// positive control: the scene sees a change
		root.getChild(0)->setVisible(!root.getChild(0)->isVisible());
		QVERIFY(first != SceneOf(root));
	}

	//! The time of the read of the scene of 10,000 objects (a number for the report, no limit: #264)
	void sceneOfTenThousandObjects()
	{
		constexpr unsigned Count = 10000;
		ccHObject          root("root");
		for (unsigned i = 0; i < Count; ++i)
		{
			root.addChild(new ccPointCloud(QString("cloud %1").arg(i)));
		}
		QCOMPARE(root.getChildrenNumber(), Count);

		const ccStateSnapshot     first = SceneOf(root);
		std::vector<std::int64_t> ns;
		for (int run = 0; run < 21; ++run)
		{
			QElapsedTimer timer;
			timer.start();
			const ccStateSnapshot scene = SceneOf(root);
			ns.push_back(timer.nsecsElapsed());
			QVERIFY(scene == first);
		}
		std::sort(ns.begin(), ns.end());
		qInfo("sceneOfTenThousandObjects: median %.3f ms, max %.3f ms for %u objects (21 reads)", ns[ns.size() / 2] / 1.0e6, ns.back() / 1.0e6, Count);
	}
};

QTEST_GUILESS_MAIN(TestLODFrameRateSceneMembers)
#include "TestLODFrameRateSceneMembers.moc"
