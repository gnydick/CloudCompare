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
#include <ccGenericMesh.h>
#include <ccMesh.h>
#include <ccPointCloud.h>
#include <ccSubMesh.h>

// Qt
#include <QObject>
#include <QTest>

// System
#include <type_traits>
#include <utility>

namespace
{
	//! Whether "Type::SetGLCacheEnabled(false)" compiles in code that is no friend of the type
	template <typename Type, typename = void>
	struct CanSetGLCache : std::false_type
	{
	};
	template <typename Type>
	struct CanSetGLCache<Type, std::void_t<decltype(Type::SetGLCacheEnabled(false))>> : std::true_type
	{
	};

	//! Whether "Type::IsGLCacheEnabled()" compiles in code that is no friend of the type
	template <typename Type, typename = void>
	struct CanReadGLCache : std::false_type
	{
	};
	template <typename Type>
	struct CanReadGLCache<Type, std::void_t<decltype(Type::IsGLCacheEnabled())>> : std::true_type
	{
	};

	//! A look-alike of a drawable type without the guard: any code turns its cache off
	struct LooseSwitch
	{
		static void SetGLCacheEnabled(bool)
		{
		}
	};

	//! A type with no cache switch at all
	struct NoSwitch
	{
	};
} // namespace

//! The switches of the GPU caches of the clouds and of the meshes (#211): what product code cannot do, at compile time
/** A check that a type refuses a call holds for any type that has no such member at all. So the check has positive
    controls: a look-alike with a public switch, and the public reader of the same types. No GL.
**/
class TestGLCacheGuards : public QObject
{
	Q_OBJECT

  private Q_SLOTS:
	void noCloudCacheSwitchForProductCode();
	void noMeshCacheSwitchForProductCode();
	void theChecksCanSeeASwitch();
};

void TestGLCacheGuards::noCloudCacheSwitchForProductCode()
{
	// "ccPointCloud::SetGLCacheEnabled(false)" does not compile in code that is no friend: this test is no friend
	QVERIFY(!(CanSetGLCache<ccPointCloud>::value));
	// product code reads the switch
	QVERIFY((CanReadGLCache<ccPointCloud>::value));
}

void TestGLCacheGuards::noMeshCacheSwitchForProductCode()
{
	// the same for the meshes, also through the types that derive from ccGenericMesh
	QVERIFY(!(CanSetGLCache<ccGenericMesh>::value));
	QVERIFY(!(CanSetGLCache<ccMesh>::value));
	QVERIFY(!(CanSetGLCache<ccSubMesh>::value));
	// product code reads the switch
	QVERIFY((CanReadGLCache<ccGenericMesh>::value));
	QVERIFY((CanReadGLCache<ccMesh>::value));
	QVERIFY((CanReadGLCache<ccSubMesh>::value));
}

void TestGLCacheGuards::theChecksCanSeeASwitch()
{
	// positive control: the check can see a switch that any code can call, a look-alike with a public one
	QVERIFY((CanSetGLCache<LooseSwitch>::value));
	// and it can see a type with no switch at all
	QVERIFY(!(CanSetGLCache<NoSwitch>::value));
	QVERIFY(!(CanReadGLCache<NoSwitch>::value));
	QVERIFY(!(CanReadGLCache<LooseSwitch>::value));
}

QTEST_MAIN(TestGLCacheGuards)
#include "TestGLCacheGuards.moc"
