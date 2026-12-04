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

// The Navlib adapter: accessor table, value conversion, result codes and the product port
// (spec, "Tests", list "Automatic, with the SDK headers"). It builds only with OPTION_SUPPORT_3DMOUSE_WITH_NAVLIB.
// The navlib functions are fakes: no TDxNavLib.lib link, no driver, no window.

// CCAppCommon (Navlib adapter)
#include <ccNavlibFunctions.h>
#include <ccNavlibPort.h>
#include <ccNavlibValue.h>

// CCAppCommon (3D mouse core)
#include <ccNavSessionCore.h>
#include <ccNavTypes.h>

// SDK (the builder's own 3DxWare SDK 4)
#include <navlib/navlib.h>

// Qt
#include <QObject>
#include <QString>
#include <QTest>

// System
#include <cstring>
#include <set>
#include <string>
#include <vector>

Q_DECLARE_METATYPE(ccNav::Property)
Q_DECLARE_METATYPE(ccNav::Value)
Q_DECLARE_METATYPE(navlib::propertyType_t)

namespace
{
	using ccNav::Property;
	using ccNav::Result;
	using ccNav::Value;

	//! The number of properties of the design (ccNav::Property: CoordinateSystem .. PointerPosition)
	constexpr int PropertyCount = static_cast<int>(Property::PointerPosition) + 1;

	//! The state of the fake navlib functions (a plain function pointer has no closure)
	/** The tests run on one thread, one at a time; init() resets it.
	**/
	struct FakeNavlib
	{
		bool                             present = true;
		long                             createResult = 0;
		navlib::nlHandle_t               handle = 77;
		navlib::propertyType_t           twoType = navlib::float_type; // the getType answer of the three
		int                              createCalls = 0;
		int                              getTypeCalls = 0;
		std::string                      appName;
		bool                             multiThreaded = true;
		long                             options = -1;
		uint32_t                         optionsSize = 0;
		std::vector<navlib::accessor_t>  table;
		std::vector<navlib::nlHandle_t>  closed;
		struct Write
		{
			navlib::nlHandle_t handle;
			std::string        name;
			navlib::value_t    value;
		};
		std::vector<Write> writes;
	};

	FakeNavlib s_fake;

	long FakeCreate(navlib::nlHandle_t* handle, const char* appName, const navlib::accessor_t table[], size_t count, const navlib::nlCreateOptions_t* options)
	{
		++s_fake.createCalls;
		s_fake.appName = appName ? appName : "";
		s_fake.table.assign(table, table + count);
		if (options)
		{
			s_fake.multiThreaded = options->bMultiThreaded;
			s_fake.options       = static_cast<long>(options->options);
			s_fake.optionsSize   = options->size;
		}
		if (s_fake.createResult == 0)
		{
			*handle = s_fake.handle;
		}
		return s_fake.createResult;
	}

	long FakeClose(navlib::nlHandle_t handle)
	{
		s_fake.closed.push_back(handle);
		return 0;
	}

	long FakeRead(navlib::nlHandle_t, navlib::property_t, navlib::value_t*)
	{
		return 0;
	}

	long FakeWrite(navlib::nlHandle_t handle, navlib::property_t name, const navlib::value_t* value)
	{
		s_fake.writes.push_back({handle, name, *value});
		return 0;
	}

	navlib::propertyType_t FakeGetType(navlib::property_t name)
	{
		++s_fake.getTypeCalls;
		const std::string property = name;
		if (property == navlib::view_fov_k || property == navlib::view_focusDistance_k || property == navlib::hit_aperture_k)
		{
			return s_fake.twoType;
		}
		return navlib::unknown_type;
	}

	bool FakePresent()
	{
		return s_fake.present;
	}

	const ccNavlibFunctions FakeFunctions{&FakeCreate, &FakeClose, &FakeRead, &FakeWrite, &FakeGetType, &FakePresent};

	//! The entry of a name in an accessor table, or nullptr
	const navlib::accessor_t* Find(const std::vector<navlib::accessor_t>& table, const char* name)
	{
		for (const navlib::accessor_t& entry : table)
		{
			if (std::strcmp(entry.name, name) == 0)
			{
				return &entry;
			}
		}
		return nullptr;
	}

	//! The SDK table entry of a name (navlib.h propertyDescription), or nullptr
	const navlib::propertyDescription_t* SdkDescription(const char* name)
	{
		for (const navlib::propertyDescription_t& description : navlib::propertyDescription)
		{
			if (std::strcmp(description.name, name) == 0)
			{
				return &description;
			}
		}
		return nullptr;
	}

	//! The 16 members of a navlib matrix, in declaration order (m00, m01, ..., m33)
	std::vector<double> Members(const navlib::matrix_t& m)
	{
		return {m.m00, m.m01, m.m02, m.m03, m.m10, m.m11, m.m12, m.m13, m.m20, m.m21, m.m22, m.m23, m.m30, m.m31, m.m32, m.m33};
	}

	bool Equal(const CCVector3d& a, const CCVector3d& b)
	{
		return a.x == b.x && a.y == b.y && a.z == b.z;
	}

	//! Two core values are equal (same alternative, same numbers)
	bool Same(const Value& a, const Value& b)
	{
		if (a.index() != b.index())
		{
			return false;
		}
		if (const bool* x = std::get_if<bool>(&a))
		{
			return *x == std::get<bool>(b);
		}
		if (const long* x = std::get_if<long>(&a))
		{
			return *x == std::get<long>(b);
		}
		if (const double* x = std::get_if<double>(&a))
		{
			return *x == std::get<double>(b);
		}
		if (const ccNav::Point* x = std::get_if<ccNav::Point>(&a))
		{
			return Equal(x->p, std::get<ccNav::Point>(b).p);
		}
		if (const ccNav::Vector* x = std::get_if<ccNav::Vector>(&a))
		{
			return Equal(x->v, std::get<ccNav::Vector>(b).v);
		}
		if (const ccNav::Box* x = std::get_if<ccNav::Box>(&a))
		{
			const ccNav::Box& y = std::get<ccNav::Box>(b);
			return Equal(x->min, y.min) && Equal(x->max, y.max);
		}
		if (const ccNav::Frustum* x = std::get_if<ccNav::Frustum>(&a))
		{
			const ccNav::Frustum& y = std::get<ccNav::Frustum>(b);
			return x->left == y.left && x->right == y.right && x->bottom == y.bottom && x->top == y.top && x->zNear == y.zNear && x->zFar == y.zFar;
		}
		if (const ccGLMatrixd* x = std::get_if<ccGLMatrixd>(&a))
		{
			return std::memcmp(x->data(), std::get<ccGLMatrixd>(b).data(), 16 * sizeof(double)) == 0;
		}
		return std::holds_alternative<std::monostate>(b);
	}

	ccGLMatrixd Counting()
	{
		ccGLMatrixd m;
		for (int i = 0; i < 16; ++i)
		{
			m.data()[i] = i;
		}
		return m;
	}
} // namespace

class TestNavlibAdapter : public QObject
{
	Q_OBJECT

  private Q_SLOTS:
	void init()
	{
		s_fake = FakeNavlib{};
	}

	void tableHoldsEachPropertyOfTheDesign()
	{
		const std::vector<navlib::accessor_t> table = ccNavlibPort::AccessorTable(5);
		QCOMPARE(PropertyCount, 23);
		QCOMPARE(static_cast<int>(table.size()), PropertyCount);

		std::set<std::string> names;
		for (int i = 0; i < PropertyCount; ++i)
		{
			const Property property = static_cast<Property>(i);
			const char*    name     = ccNavlibPropertyName(property);
			QVERIFY(name != nullptr);
			QVERIFY2(Find(table, name) != nullptr, name);
			QCOMPARE(ccNavlibPropertyFromName(name), std::optional<Property>(property));
			names.insert(name);
		}
		QCOMPARE(static_cast<int>(names.size()), PropertyCount); // one entry each
		QVERIFY(!ccNavlibPropertyFromName("view.target").has_value());
		QVERIFY(!ccNavlibPropertyFromName(nullptr).has_value());

		// a sample of the SDK names
		QCOMPARE(std::string(ccNavlibPropertyName(Property::ViewAffine)), std::string("view.affine"));
		QCOMPARE(std::string(ccNavlibPropertyName(Property::HitSelectionOnly)), std::string("hit.selectionOnly"));
		QCOMPARE(std::string(ccNavlibPropertyName(Property::PointerPosition)), std::string("pointer.position"));
	}

	void tableHasNoKeyEvent()
	{
		const std::vector<navlib::accessor_t> table = ccNavlibPort::AccessorTable(5);
		QVERIFY(Find(table, navlib::events_keyPress_k) == nullptr);
		QVERIFY(Find(table, navlib::events_keyRelease_k) == nullptr);
	}

	//! #234: pivot.user has a getter (the session answers true) and no setter
	void tableAnswersUserPivotWithGetterOnly()
	{
		const std::vector<navlib::accessor_t> table = ccNavlibPort::AccessorTable(5);
		const navlib::accessor_t*             entry = Find(table, navlib::pivot_user_k);
		QVERIFY(entry != nullptr);
		QVERIFY(entry->fnGet != nullptr);
		QVERIFY(entry->fnSet == nullptr);
		QVERIFY(ccNavlibPropertyFromName(navlib::pivot_user_k) == Property::PivotUser);
	}

	void eachEntryPointsToTheAdapterEntry()
	{
		const std::vector<navlib::accessor_t> table = ccNavlibPort::AccessorTable(1234);
		QVERIFY(!table.empty());
		const navlib::fnGetProperty_t get = table.front().fnGet;
		navlib::fnSetProperty_t       set = nullptr;
		QVERIFY(get != nullptr);
		for (const navlib::accessor_t& entry : table)
		{
			QCOMPARE(entry.param, navlib::param_t(1234));
			QVERIFY(entry.fnGet == get);
			if (entry.fnSet)
			{
				if (!set)
				{
					set = entry.fnSet;
				}
				QVERIFY(entry.fnSet == set);
			}
		}
		QVERIFY(set != nullptr);
	}

	void accessAgreesWithSdkTable()
	{
		const std::vector<navlib::accessor_t> table = ccNavlibPort::AccessorTable(5);
		for (const navlib::accessor_t& entry : table)
		{
			const navlib::propertyDescription_t* description = SdkDescription(entry.name);
			QVERIFY2(description != nullptr, entry.name);
			const bool writes = description->client == navlib::ewrite_access || description->client == navlib::eread_write_access;
			QVERIFY2((entry.fnSet != nullptr) == writes, entry.name);
		}
		// controls: two read-only properties and two that the navlib sets
		QVERIFY(Find(table, navlib::view_frustum_k)->fnSet == nullptr);
		QVERIFY(Find(table, navlib::model_extents_k)->fnSet == nullptr);
		QVERIFY(Find(table, navlib::view_affine_k)->fnSet != nullptr);
		QVERIFY(Find(table, navlib::motion_k)->fnSet != nullptr);
	}

	void valueRoundTrip_data()
	{
		QTest::addColumn<Property>("property");
		QTest::addColumn<Value>("value");
		QTest::addColumn<navlib::propertyType_t>("wireType");

		QTest::newRow("bool") << Property::PivotVisible << Value(true) << navlib::bool_type;
		QTest::newRow("long") << Property::Transaction << Value(42L) << navlib::long_type;
		QTest::newRow("double") << Property::ViewFov << Value(0.625) << navlib::double_type;
		QTest::newRow("point") << Property::PivotPosition << Value(ccNav::Point{CCVector3d(1, -2, 3.5)}) << navlib::point_type;
		QTest::newRow("vector") << Property::HitDirection << Value(ccNav::Vector{CCVector3d(0, 0.6, -0.8)}) << navlib::vector_type;
		QTest::newRow("box") << Property::ViewExtents << Value(ccNav::Box{CCVector3d(-1, -2, -3), CCVector3d(4, 5, 6)}) << navlib::box_type;
		QTest::newRow("frustum") << Property::ViewFrustum << Value(ccNav::Frustum{-1, 1, -0.5, 0.5, 0.1, 100}) << navlib::frustum_type;
		QTest::newRow("matrix") << Property::ViewAffine << Value(Counting()) << navlib::matrix_type;
	}

	void valueRoundTrip()
	{
		QFETCH(Property, property);
		QFETCH(Value, value);
		QFETCH(navlib::propertyType_t, wireType);

		navlib::value_t wire;
		ccNavlibFromCore(value, wireType, wire);
		QCOMPARE(wire.type, wireType);

		Value back;
		QVERIFY(ccNavlibToCore(wire, property, back));
		QVERIFY(Same(back, value));
	}

	void toCoreRefusesTheWrongType()
	{
		Value           out;
		navlib::value_t wire(true);
		QVERIFY(!ccNavlibToCore(wire, Property::ViewAffine, out));
		QVERIFY(std::holds_alternative<std::monostate>(out));
		navlib::value_t number(2.0);
		QVERIFY(!ccNavlibToCore(number, Property::Motion, out));
		// the navlib may give float_type or double_type for a two-type property: both convert
		QVERIFY(ccNavlibToCore(navlib::value_t(0.5f), Property::HitAperture, out));
		QCOMPARE(std::get<double>(out), 0.5);
		QVERIFY(ccNavlibToCore(navlib::value_t(0.25), Property::HitAperture, out));
		QCOMPARE(std::get<double>(out), 0.25);
	}

	void matrixKeepsOrder()
	{
		navlib::value_t wire;
		ccNavlibFromCore(Value(Counting()), navlib::matrix_type, wire);
		QCOMPARE(wire.type, navlib::matrix_type);
		const std::vector<double> members = Members(wire.matrix);
		for (int i = 0; i < 16; ++i)
		{
			QCOMPARE(members[i], double(i));
		}

		Value back;
		QVERIFY(ccNavlibToCore(wire, Property::ViewAffine, back));
		const double* data = std::get<ccGLMatrixd>(back).data();
		for (int i = 0; i < 16; ++i)
		{
			QCOMPARE(data[i], double(i));
		}
	}

	//! A known pose: the eye of a ccGLMatrixd (data()[12..14], the translation column) is m30, m31, m32 of the navlib matrix
	void matrixEyeIsRowThree()
	{
		ccGLMatrixd pose; // identity rotation
		pose.data()[12] = 7.0;
		pose.data()[13] = -8.0;
		pose.data()[14] = 9.5;

		navlib::value_t wire;
		ccNavlibFromCore(Value(pose), navlib::matrix_type, wire);
		QCOMPARE(wire.matrix.m30, 7.0);
		QCOMPARE(wire.matrix.m31, -8.0);
		QCOMPARE(wire.matrix.m32, 9.5);
		QCOMPARE(wire.matrix.m33, 1.0);
		QCOMPARE(wire.matrix.m03, 0.0); // not the row-major place of the eye
		QCOMPARE(wire.matrix.m00, 1.0);

		Value back;
		QVERIFY(ccNavlibToCore(wire, Property::ViewAffine, back));
		const CCVector3d eye = std::get<ccGLMatrixd>(back).getTranslationAsVec3D();
		QCOMPARE(eye.x, 7.0);
		QCOMPARE(eye.y, -8.0);
		QCOMPARE(eye.z, 9.5);
	}

	void twoTypePropertiesFollowGetType_data()
	{
		QTest::addColumn<Property>("property");
		QTest::addColumn<navlib::propertyType_t>("type");

		QTest::newRow("view.fov float") << Property::ViewFov << navlib::float_type;
		QTest::newRow("view.fov double") << Property::ViewFov << navlib::double_type;
		QTest::newRow("view.focusDistance float") << Property::ViewFocusDistance << navlib::float_type;
		QTest::newRow("view.focusDistance double") << Property::ViewFocusDistance << navlib::double_type;
		QTest::newRow("hit.aperture float") << Property::HitAperture << navlib::float_type;
		QTest::newRow("hit.aperture double") << Property::HitAperture << navlib::double_type;
	}

	void twoTypePropertiesFollowGetType()
	{
		QFETCH(Property, property);
		QFETCH(navlib::propertyType_t, type);

		s_fake.twoType = type;
		ccNavlibPort port(FakeFunctions);
		QCOMPARE(port.create(QStringLiteral("CloudCompare3DAccel"), 9), 0L);
		QVERIFY(s_fake.getTypeCalls >= 3);

		QCOMPARE(port.write(property, Value(0.25)), 0L);
		QCOMPARE(static_cast<int>(s_fake.writes.size()), 1);
		const FakeNavlib::Write& write = s_fake.writes.front();
		QCOMPARE(write.handle, s_fake.handle);
		QCOMPARE(write.name, std::string(ccNavlibPropertyName(property)));
		QCOMPARE(write.value.type, type);
		QCOMPARE(type == navlib::float_type ? double(write.value.f) : write.value.d, 0.25);
	}

	//! The adapter get entry of a live session converts with the getType answer (hit.aperture needs no view)
	void getEntryFollowsGetType_data()
	{
		QTest::addColumn<navlib::propertyType_t>("type");
		QTest::newRow("float") << navlib::float_type;
		QTest::newRow("double") << navlib::double_type;
	}

	void getEntryFollowsGetType()
	{
		QFETCH(navlib::propertyType_t, type);

		s_fake.twoType = type;
		ccNavlibPort             port(FakeFunctions);
		ccNavSessionCore::Config config;
		config.applicationName = QStringLiteral("CloudCompare3DAccel");
		config.port            = &port;
		ccNavSessionCore session(config, nullptr);
		QCOMPARE(session.open(), 0L);
		QCOMPARE(s_fake.createCalls, 1);

		const navlib::accessor_t* aperture = Find(s_fake.table, navlib::hit_aperture_k);
		QVERIFY(aperture && aperture->fnGet && aperture->fnSet);
		QCOMPARE(aperture->param, navlib::param_t(session.cookie()));

		const navlib::value_t in(0.5f); // the navlib may send float_type
		QCOMPARE(aperture->fnSet(aperture->param, navlib::hit_aperture_k, &in), 0L);
		navlib::value_t out;
		QCOMPARE(aperture->fnGet(aperture->param, navlib::hit_aperture_k, &out), 0L);
		QCOMPARE(out.type, type);
		QCOMPARE(type == navlib::float_type ? double(out.f) : out.d, 0.5);

		// a wrong value type is an invalid argument; an unknown name is not found; a dead cookie fails
		const navlib::value_t wrong(true);
		QCOMPARE(aperture->fnSet(aperture->param, navlib::hit_aperture_k, &wrong), ccNavlibResultCode(Result::InvalidArgument));
		QVERIFY(aperture->fnGet(aperture->param, "view.target", &out) != 0);
		QCOMPARE(aperture->fnGet(aperture->param + 1000, navlib::hit_aperture_k, &out), ccNavlibResultCode(Result::Failed));

		session.close();
		QCOMPARE(static_cast<int>(s_fake.closed.size()), 1);
		QCOMPARE(s_fake.closed.front(), s_fake.handle);
	}

	void createGetsApplicationNameAndOptions()
	{
		ccNavlibPort port(FakeFunctions);
		QCOMPARE(port.create(QStringLiteral("CloudCompare3DAccel"), 31), 0L);
		QCOMPARE(s_fake.createCalls, 1);
		QCOMPARE(s_fake.appName, std::string("CloudCompare3DAccel"));
		QCOMPARE(s_fake.multiThreaded, false);
		QCOMPARE(s_fake.options, static_cast<long>(navlib::none));
		QCOMPARE(s_fake.optionsSize, static_cast<uint32_t>(sizeof(navlib::nlCreateOptions_t)));
		QCOMPARE(static_cast<int>(s_fake.table.size()), PropertyCount);
		for (const navlib::accessor_t& entry : s_fake.table)
		{
			QCOMPARE(entry.param, navlib::param_t(31));
		}

		// close once, then no more
		port.close();
		port.close();
		QCOMPARE(static_cast<int>(s_fake.closed.size()), 1);
		QCOMPARE(s_fake.closed.front(), s_fake.handle);
		QVERIFY(port.write(Property::Motion, Value(false)) != 0); // no instance
		QVERIFY(s_fake.writes.empty());
	}

	void failedCreateKeepsNoInstance()
	{
		s_fake.createResult = ccNavlibResultCode(Result::Failed);
		ccNavlibPort port(FakeFunctions);
		QCOMPARE(port.create(QStringLiteral("CloudCompare3DAccel"), 3), ccNavlibResultCode(Result::Failed));
		port.close();
		QVERIFY(s_fake.closed.empty());
		QVERIFY(port.write(Property::Motion, Value(false)) != 0);
		QVERIFY(s_fake.writes.empty());
	}

	void writeSendsMotionFalse()
	{
		ccNavlibPort port(FakeFunctions);
		QCOMPARE(port.create(QStringLiteral("CloudCompare3DAccel"), 3), 0L);
		QCOMPARE(port.write(Property::Motion, Value(false)), 0L);
		QCOMPARE(static_cast<int>(s_fake.writes.size()), 1);
		QCOMPARE(s_fake.writes.front().name, std::string("motion"));
		QCOMPARE(s_fake.writes.front().value.type, navlib::bool_type);
		QCOMPARE(s_fake.writes.front().value.b, navlib::bool_t(0));
		QVERIFY(port.write(Property::Motion, Value()) != 0); // no value
		QCOMPARE(static_cast<int>(s_fake.writes.size()), 1);
	}

	//! Review Focus 1: TDxNavLib.dll does not load
	void libraryMissingSkipsCreate()
	{
		s_fake.present = false;
		ccNavlibPort port(FakeFunctions);
		QCOMPARE(port.create(QStringLiteral("CloudCompare3DAccel"), 3), ccNavlibPort::LibraryMissing);
		QCOMPARE(s_fake.createCalls, 0);
		QCOMPARE(s_fake.getTypeCalls, 0); // no navlib function runs without the library
		port.close();
		QVERIFY(s_fake.closed.empty());

		// positive control: the same port creates once the library loads
		s_fake.present = true;
		QCOMPARE(port.create(QStringLiteral("CloudCompare3DAccel"), 3), 0L);
		QCOMPARE(s_fake.createCalls, 1);
	}

	//! The two "no create" results differ, so a caller can tell a missing library from a refused open
	void libraryMissingIsNotOpenRefused()
	{
		QCOMPARE(ccNavlibPort::LibraryMissing, -2L);
		QVERIFY(ccNavlibPort::LibraryMissing != ccNavSessionCore::OpenRefused);
		QVERIFY(ccNavlibPort::LibraryMissing != 0);
	}

	//! A create with no library closes the open instance first (no instance stays open after LibraryMissing)
	void libraryMissingClosesTheOpenInstance()
	{
		ccNavlibPort port(FakeFunctions);
		QCOMPARE(port.create(QStringLiteral("CloudCompare3DAccel"), 3), 0L);
		QVERIFY(s_fake.closed.empty());

		s_fake.present = false;
		QCOMPARE(port.create(QStringLiteral("CloudCompare3DAccel"), 4), ccNavlibPort::LibraryMissing);
		QCOMPARE(static_cast<int>(s_fake.closed.size()), 1);
		QCOMPARE(s_fake.closed.front(), s_fake.handle);
		QCOMPARE(s_fake.createCalls, 1);
		QVERIFY(port.write(Property::Motion, Value(false)) != 0); // no instance
		QVERIFY(s_fake.writes.empty());
	}

	void resultCodes()
	{
		QCOMPARE(ccNavlibResultCode(Result::Ok), 0L);
		QCOMPARE(ccNavlibResultCode(Result::InvalidOperation), navlib::make_result_code(navlib::navlib_errc::invalid_operation));
		QCOMPARE(ccNavlibResultCode(Result::NoDataAvailable), navlib::make_result_code(navlib::navlib_errc::no_data_available));
		QCOMPARE(ccNavlibResultCode(Result::InvalidArgument), navlib::make_result_code(navlib::navlib_errc::invalid_argument));
		QCOMPARE(ccNavlibResultCode(Result::Failed), navlib::make_result_code(navlib::navlib_errc::error));
		for (Result result : {Result::InvalidOperation, Result::NoDataAvailable, Result::InvalidArgument, Result::Failed})
		{
			QVERIFY(ccNavlibResultCode(result) != 0);
		}
	}
};

QTEST_MAIN(TestNavlibAdapter)
#include "TestNavlibAdapter.moc"
