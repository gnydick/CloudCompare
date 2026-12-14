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

//! Golden equivalence of the OBJ reader (#188)
/** Each row writes a small OBJ file (raw bytes: line ends, BOM and encoding are exact), loads it with ObjFilter
    and describes the whole result as text: the return code, every log message, and every entity with every value
    (floats as exact hexadecimal). The text must equal the snapshot in golden/obj-reader/<row>.txt.
    The snapshots were written by the reader of BASE f343f8f3 (QTextStream + QString), before the byte parser.
    'numbers_random' was written again by that same reader, when the order of its tokens was fixed (#214).
    A row marked 'digest' stores the SHA-256 of the text instead (large generated files).
    Set CC_OBJ_GOLDEN_WRITE=1 to write the snapshots instead of comparing (only to record a deliberate change).
**/

// qCoreIO
#include <ObjFilter.h>

// qCC_db
#include <ccHObject.h>
#include <ccLog.h>
#include <ccMaterial.h>
#include <ccMaterialSet.h>
#include <ccMesh.h>
#include <ccPointCloud.h>
#include <ccPolyline.h>
#include <ccProgressDialog.h>
#include <ccSubMesh.h>

// qCC_io
#include <FileIOFilter.h>

// Qt
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QObject>
#include <QProgressDialog>
#include <QStringEncoder>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QWidget>

// System
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <type_traits>
#include <utility>

namespace
{
	//! Records every log message
	class RecordingLog : public ccLog
	{
	  public:
		QStringList messages;

		void logMessage(const Message& message) override
		{
			messages << QString("%1 %2").arg(message.level).arg(message.text);
		}
	};

	RecordingLog s_log;

	//! How a row loads its file
	enum class Run
	{
		Plain,    //!< no parent widget (no progress dialog)
		Progress, //!< a parent widget: the progress dialog runs
		Cancel,   //!< a parent widget, and the progress dialog is cancelled at the first event loop pass
	};

	//! The exact value: C99 hexadecimal float (QString::asprintf has no %a), or the bits of a NaN
	QString Hex(double value)
	{
		std::uint64_t bits = 0;
		std::memcpy(&bits, &value, sizeof(bits));
		if (std::isnan(value))
		{
			return QString("nan:%1").arg(bits, 16, 16, QChar('0'));
		}
		char buffer[64];
		std::snprintf(buffer, sizeof(buffer), "%a", value);
		return QString::fromLatin1(buffer);
	}

	QString Hex(float value)
	{
		std::uint32_t bits = 0;
		std::memcpy(&bits, &value, sizeof(bits));
		// a float converts to double exactly
		return std::isnan(value) ? QString("nan:%1").arg(bits, 8, 16, QChar('0')) : Hex(static_cast<double>(value));
	}

	QString Flags(const ccHObject* e)
	{
		return QString("enabled=%1 visible=%2 locked=%3").arg(e->isEnabled()).arg(e->isVisible()).arg(e->isLocked());
	}

	void DescribeCloud(const ccPointCloud* cloud, const QString& indent, QStringList& out)
	{
		const CCVector3d& shift = cloud->getGlobalShift();
		out << indent + QString("points=%1 shift=(%2 %3 %4) scale=%5 hasNormals=%6 hasColors=%7")
		                    .arg(cloud->size())
		                    .arg(Hex(shift.x), Hex(shift.y), Hex(shift.z), Hex(cloud->getGlobalScale()))
		                    .arg(cloud->hasNormals())
		                    .arg(cloud->hasColors());
		for (unsigned i = 0; i < cloud->size(); ++i)
		{
			const CCVector3* P    = cloud->getPoint(i);
			QString          line = indent + QString("  p%1 %2 %3 %4").arg(i).arg(Hex(P->x), Hex(P->y), Hex(P->z));
			if (cloud->hasNormals())
			{
				line += QString(" n=%1").arg(cloud->getPointNormalIndex(i));
			}
			out << line;
		}
	}

	void DescribeMesh(ccMesh* mesh, const QString& indent, QStringList& out)
	{
		out << indent + QString("triangles=%1 normalsShown=%2 triNormsShown=%3 materialsShown=%4 hasTriNormals=%5 hasMaterials=%6 hasTextures=%7")
		                    .arg(mesh->size())
		                    .arg(mesh->normalsShown())
		                    .arg(mesh->triNormsShown())
		                    .arg(mesh->materialsShown())
		                    .arg(mesh->hasTriNormals())
		                    .arg(mesh->hasMaterials())
		                    .arg(mesh->hasTextures());
		if (const ccMaterialSet::Shared materials = mesh->getMaterialSet())
		{
			QStringList names;
			for (const ccMaterial::CShared& m : *materials)
			{
				names << m->getName();
			}
			out << indent + QString("materials=[%1]").arg(names.join("|"));
		}
		if (const NormsIndexesTableType::Shared normals = mesh->getTriNormsTable())
		{
			QStringList values;
			for (unsigned i = 0; i < normals->currentSize(); ++i)
			{
				values << QString::number(normals->getValue(i));
			}
			out << indent + QString("triNormsTable=[%1]").arg(values.join(" "));
		}
		if (const TextureCoordsContainer::Shared tc = mesh->getTexCoordinatesTable())
		{
			QStringList values;
			for (unsigned i = 0; i < tc->currentSize(); ++i)
			{
				values << Hex(tc->getValue(i).tx) + "," + Hex(tc->getValue(i).ty);
			}
			out << indent + QString("texCoords=[%1]").arg(values.join(" "));
		}
		for (unsigned i = 0; i < mesh->size(); ++i)
		{
			const CCCoreLib::VerticesIndexes* t    = mesh->getTriangleVertIndexes(i);
			QString                           line = indent + QString("  t%1 %2 %3 %4").arg(i).arg(t->i1).arg(t->i2).arg(t->i3);
			if (mesh->arePerTriangleNormalsEnabled())
			{
				int a = 0, b = 0, c = 0;
				mesh->getTriangleNormalIndexes(i, a, b, c);
				line += QString(" n=%1,%2,%3").arg(a).arg(b).arg(c);
			}
			if (mesh->hasPerTriangleTexCoordIndexes())
			{
				int a = 0, b = 0, c = 0;
				mesh->getTriangleTexCoordinatesIndexes(i, a, b, c);
				line += QString(" tc=%1,%2,%3").arg(a).arg(b).arg(c);
			}
			if (mesh->hasPerTriangleMtlIndexes())
			{
				line += QString(" m=%1").arg(mesh->getTriangleMtlIndex(i));
			}
			out << line;
		}
	}

	void Describe(ccHObject* e, const QString& indent, QStringList& out)
	{
		if (e->isA(CC_TYPES::MESH))
		{
			out << indent + QString("mesh '%1' %2").arg(e->getName(), Flags(e));
			DescribeMesh(static_cast<ccMesh*>(e), indent + "  ", out);
		}
		else if (e->isA(CC_TYPES::SUB_MESH))
		{
			ccSubMesh* sub = static_cast<ccSubMesh*>(e);
			out << indent + QString("submesh '%1' %2 materialsShown=%3 normalsShown=%4 triNormsShown=%5")
			                    .arg(e->getName(), Flags(e))
			                    .arg(sub->materialsShown())
			                    .arg(sub->normalsShown())
			                    .arg(sub->triNormsShown());
			QStringList indexes;
			for (unsigned i = 0; i < sub->size(); ++i)
			{
				indexes << QString::number(sub->getTriGlobalIndex(i));
			}
			out << indent + QString("  triangles=[%1]").arg(indexes.join(" "));
		}
		else if (e->isA(CC_TYPES::POINT_CLOUD))
		{
			out << indent + QString("cloud '%1' %2").arg(e->getName(), Flags(e));
			DescribeCloud(static_cast<ccPointCloud*>(e), indent + "  ", out);
		}
		else if (e->isA(CC_TYPES::POLY_LINE))
		{
			ccPolyline* poly = static_cast<ccPolyline*>(e);
			QStringList indexes;
			for (unsigned i = 0; i < poly->size(); ++i)
			{
				indexes << QString::number(poly->getPointGlobalIndex(i));
			}
			out << indent + QString("polyline '%1' %2 closed=%3 points=[%4]").arg(e->getName(), Flags(e)).arg(poly->isClosed()).arg(indexes.join(" "));
		}
		else
		{
			out << indent + QString("entity class=%1 '%2' %3").arg(static_cast<qulonglong>(e->getClassID())).arg(e->getName(), Flags(e));
		}
		for (unsigned i = 0; i < e->getChildrenNumber(); ++i)
		{
			Describe(e->getChild(i), indent + "  ", out);
		}
	}

	//! A deterministic generator (the same numbers on every platform)
	class Lcg
	{
	  public:
		std::uint32_t next()
		{
			m_state = m_state * 6364136223846793005ull + 1442695040888963407ull;
			return static_cast<std::uint32_t>(m_state >> 33);
		}
		std::uint32_t below(std::uint32_t n)
		{
			return next() % n;
		}

	  private:
		std::uint64_t m_state = 188;
	};

	//! Appends a number token in one of many forms, valid or not
	/** It returns nothing, on purpose: a call cannot stand inside an expression, where the compiler chooses the
	    order of two calls. The tokens of a line are drawn in statement order, with every compiler (#214).
	**/
	void AppendRandomNumber(Lcg& r, QByteArray& out)
	{
		static const char* const Specials[] = {
		    "inf", "-inf", "+inf", "INF", "nan", "-nan", "NaN", "infinity", "1e400", "-1e400", "1e-400", "4.9e-324",
		    "2.2250738585072011e-308", "2.2250738585072014e-308", "1.7976931348623157e308", "1.7976931348623159e308",
		    "3.4028235e38", "3.4028236e38", "1e-46", "1.4e-45", "7e-46", "16777217", "0x10", "1,5", "1.5x", "e5", "-",
		    "+", ".", "1e", "1e+", "--1", "+-1", "1..2", "١", "1.5\xC2\xA0", "0.1", "-0", "+0", "-0.0e0", "00001.5",
		    "9007199254740993", "0.30000000000000004", "123456789012345678901234567890", ".e1", "5.e-3", "-.5"};
		if (r.below(10) == 0)
		{
			out += Specials[r.below(sizeof(Specials) / sizeof(Specials[0]))];
			return;
		}
		QByteArray s;
		switch (r.below(4))
		{
		case 0:
			s += '-';
			break;
		case 1:
			s += '+';
			break;
		default:
			break;
		}
		const std::uint32_t intDigits = r.below(4) == 0 ? r.below(20) : r.below(4);
		for (std::uint32_t i = 0; i < intDigits; ++i)
		{
			s += static_cast<char>('0' + r.below(10));
		}
		if (r.below(4) != 0)
		{
			s += '.';
			const std::uint32_t fracDigits = r.below(4) == 0 ? r.below(30) : r.below(8);
			for (std::uint32_t i = 0; i < fracDigits; ++i)
			{
				s += static_cast<char>('0' + r.below(10));
			}
		}
		if (r.below(5) == 0)
		{
			s += r.below(2) ? 'e' : 'E';
			switch (r.below(3))
			{
			case 0:
				s += '-';
				break;
			case 1:
				s += '+';
				break;
			default:
				break;
			}
			const std::uint32_t expDigits = r.below(4);
			for (std::uint32_t i = 0; i < expDigits; ++i)
			{
				s += static_cast<char>('0' + r.below(10));
			}
		}
		if (s.isEmpty())
		{
			s = "0";
		}
		out += s;
	}

	// a token call that returns a value could stand twice in one expression again (#214)
	static_assert(std::is_void_v<decltype(AppendRandomNumber(std::declval<Lcg&>(), std::declval<QByteArray&>()))>,
	              "AppendRandomNumber must return nothing");

	//! Appends one line: the keyword, then 'count' number tokens, drawn left to right
	void AppendNumbersLine(Lcg& r, const char* keyword, int count, QByteArray& obj)
	{
		obj += keyword;
		for (int i = 0; i < count; ++i)
		{
			obj += ' ';
			AppendRandomNumber(r, obj);
		}
		obj += '\n';
	}

	//! vertices, texture coordinates and normals with numbers in many forms
	/** One textured face with per-face normals: the mesh keeps the whole texture coordinates and normals tables.
	**/
	QByteArray RandomNumbersFile()
	{
		Lcg        r;
		QByteArray obj = "mtllib m.mtl\nv 0 0 0\n";
		for (int i = 0; i < 20000; ++i)
		{
			AppendNumbersLine(r, "v", 3, obj);
		}
		for (int i = 0; i < 5000; ++i)
		{
			AppendNumbersLine(r, "vt", 2, obj);
		}
		for (int i = 0; i < 5000; ++i)
		{
			AppendNumbersLine(r, "vn", 3, obj);
		}
		obj += "usemtl red\nf 1/1/1 2/2/2 3/3/3\n";
		return obj;
	}

	//! A grid mesh of more than 4096 lines (the progress dialog updates every 2048 lines)
	QByteArray GridFile()
	{
		const int  side = 40;
		QByteArray obj  = "mtllib m.mtl\no grid\n";
		for (int j = 0; j < side; ++j)
		{
			for (int i = 0; i < side; ++i)
			{
				obj += QByteArray("v ") + QByteArray::number(i * 0.25) + " " + QByteArray::number(std::sin(i * 0.3) * std::cos(j * 0.2), 'f', 6) + " " + QByteArray::number(j * 0.25) + "\n";
				obj += QByteArray("vt ") + QByteArray::number(i / 39.0, 'f', 6) + " " + QByteArray::number(j / 39.0, 'f', 6) + "\n";
				obj += "vn 0 1 0\n";
			}
		}
		obj += "usemtl red\n";
		for (int j = 0; j + 1 < side; ++j)
		{
			for (int i = 0; i + 1 < side; ++i)
			{
				const QByteArray a = QByteArray::number(j * side + i + 1);
				const QByteArray b = QByteArray::number(j * side + i + 2);
				const QByteArray c = QByteArray::number((j + 1) * side + i + 1);
				const QByteArray d = QByteArray::number((j + 1) * side + i + 2);
				obj += "f " + a + "/" + a + "/" + a + " " + b + "/" + b + "/" + b + " " + c + "/" + c + "/" + c + "\n";
				obj += "f " + b + "/" + b + "/" + b + " " + d + "/" + d + "/" + d + " " + c + "/" + c + "/" + c + "\n";
			}
		}
		return obj;
	}

	QByteArray Utf16LE(const QByteArray& utf8)
	{
		QStringEncoder encoder(QStringConverter::Utf16LE, QStringConverter::Flag::WriteBom);
		return encoder.encode(QString::fromUtf8(utf8));
	}

	const QByteArray Mtl = "newmtl red\nKd 1 0 0\n"
	                       "newmtl my material\nKd 0 1 0\n"
	                       "newmtl blue\nKd 0 0 1\n";

	const QByteArray Quad = "v 0 0 0\nv 1 0 0\nv 1 1 0\nv 0 1 0\n";
} // namespace

class TestObjGolden : public QObject
{
	Q_OBJECT
  private slots:

	void initTestCase()
	{
		ccLog::RegisterInstance(&s_log);
		ccLog::SetVerbosityLevel(ccLog::LOG_VERBOSE);
	}

	//! The file of the row 'numbers_random' is the same text with every compiler (#214)
	/** The tokens of a line are drawn left to right: the first token of the line is the first one drawn.
	    The expected text is arithmetic, not a run. The first token, by hand, from the state 188
	    (state = state x 6364136223846793005 + 1442695040888963407 modulo 2^64; a draw is state >> 33):
	      draw 1 = 2014996065, modulo 10 = 5: not a special token
	      draw 2 = 1612612229, modulo 4 = 1: the sign '+'
	      draw 3 = 1494873534, modulo 4 = 2: not 0, so the count of integer digits is the next draw modulo 4
	      draw 4 = 2042014980, modulo 4 = 0: no integer digit
	      draw 5 = 1731200152, modulo 4 = 0: no '.'
	      draw 6 = 462502977, modulo 5 = 2: no exponent
	    so the first token is "+". The other lines and the SHA-256 come from a second implementation of the same
	    rules (a Python script, not this program) that draws the tokens of each line left to right.
	**/
	void randomNumbersFileDrawsTokensLeftToRight()
	{
		const QByteArray        obj   = RandomNumbersFile();
		const QList<QByteArray> lines = obj.split('\n');
		QCOMPARE(lines.size(), 30005); // 30004 lines, and nothing after the last line end
		QCOMPARE(lines[0], QByteArray("mtllib m.mtl"));
		QCOMPARE(lines[1], QByteArray("v 0 0 0"));

		// control: the three tokens of the first line differ, so another draw order gives another line
		const QList<QByteArray> first = lines[2].split(' ');
		QCOMPARE(first.size(), 4);
		QVERIFY(first[1] != first[2] && first[2] != first[3] && first[1] != first[3]);

		QCOMPARE(lines[2], QByteArray("v + +1455.9726333908388521815761600 +446e-254"));
		QCOMPARE(lines[3], QByteArray("v 512195376092084421.5 7e-46 220.8872"));
		QCOMPARE(lines[4], QByteArray("v 4 233745701226.4177383711097645 00001.5"));
		QCOMPARE(lines[5], QByteArray("v 1.7976931348623157e308 0 424.2"));
		QCOMPARE(lines[20002], QByteArray("vt 43.0544655E-978 .98"));
		QCOMPARE(lines[25002], QByteArray("vn 7 -391.777 -987.6"));
		QCOMPARE(lines[30002], QByteArray("usemtl red"));

		// every line
		QCOMPARE(obj.size(), 985364);
		QCOMPARE(QCryptographicHash::hash(obj, QCryptographicHash::Sha256).toHex(), QByteArray("bf637138759453f9d688b7a1fa129f26f323be1e80aa640aea6485cf379c3119"));
	}

	void golden_data()
	{
		QTest::addColumn<QByteArray>("obj");   // the OBJ file (raw bytes)
		QTest::addColumn<QByteArray>("mtl");   // m.mtl beside it (none if empty)
		QTest::addColumn<int>("shiftMode");    // ccGlobalShiftManager::Mode
		QTest::addColumn<int>("run");          // Run
		QTest::addColumn<bool>("digest");      // the snapshot holds the SHA-256 of the description

		const int noShift   = ccGlobalShiftManager::NO_DIALOG;
		const int autoShift = ccGlobalShiftManager::NO_DIALOG_AUTO_SHIFT;
		const int plain     = static_cast<int>(Run::Plain);

		// --- content
		QTest::newRow("empty") << QByteArray() << QByteArray() << noShift << plain << false;
		QTest::newRow("comments_only") << QByteArray("# comment\n\n// slash comment\n   \n#v 1 2 3\n/v 1 2 3\n") << QByteArray() << noShift << plain << false;
		QTest::newRow("points") << QByteArray("v 1 2 3\nv 4.5 -6.25 7e2\nv 1 2 3 0.5 0.25 1\nv 0.1 0.2 0.3 255 128 0\n") << QByteArray() << noShift << plain << false;
		QTest::newRow("faces_v") << (Quad + "f 1 2 3\nf 1 3 4\n") << QByteArray() << noShift << plain << false;
		QTest::newRow("faces_v_vt") << ("mtllib m.mtl\n" + Quad + "vt 0 0\nvt 1 0\nvt 1 1\nvt 0 1\nusemtl red\nf 1/1 2/2 3/3\nf 1/1 3/3 4/4\n") << Mtl << noShift << plain << false;
		QTest::newRow("faces_v_vn") << (Quad + "vn 0 0 1\nvn 0 0 -1\nf 1//1 2//1 3//2\nf 1//2 3//2 4//1\n") << QByteArray() << noShift << plain << false;
		QTest::newRow("faces_v_vt_vn") << ("mtllib m.mtl\n" + Quad + "vt 0 0\nvt 1 0\nvt 1 1\nvt 0 1\nvn 0 0 1\nusemtl blue\nf 1/1/1 2/2/1 3/3/1\nf 1/1/1 3/3/1 4/4/1\n") << Mtl << noShift << plain << false;
		QTest::newRow("normals_per_vertex") << (Quad + "vn 0 0 1\nvn 0 0 1\nvn 0 1 0\nvn 1 0 0\nf 1 2 3\nf 1 3 4\n") << QByteArray() << noShift << plain << false;
		QTest::newRow("normals_neither") << (Quad + "vn 0 0 1\nvn 0 0 1\nf 1 2 3\n") << QByteArray() << noShift << plain << false;
		QTest::newRow("invalid_normals") << (Quad + "vn 1 1 1\nvn 0 0 2\nvn 0 0 0\nvn 0 0 1\nf 1 2 3\n") << QByteArray() << noShift << plain << false;
		QTest::newRow("polygons") << QByteArray("v 0 0 0\nv 1 0 0\nv 2 0.5 0\nv 1 1 0\nv 0 1 0\nv 0.5 0.5 0\nv 3 3 0\nv 4 3 0\nv 4 4 0\nv 3 4 0\n"
		                                        "f 7 8 9 10\n"     // quad: a fan
		                                        "f 1 2 3 4 5\n"    // pentagon: tessellated
		                                        "f 1 2 6 4 5 3\n"  // self-crossing hexagon
		                                        "f 1 2 3 4 5 1\n") // repeated vertex
		                          << QByteArray() << noShift << plain << false;
		QTest::newRow("polygon_collinear") << QByteArray("v 0 0 0\nv 1 0 0\nv 2 0 0\nv 3 0 0\nv 4 0 0\nf 1 2 3 4 5\n") << QByteArray() << noShift << plain << false;
		QTest::newRow("polygon_forward_vertex") << QByteArray("v 0 0 0\nv 1 0 0\nv 1 1 0\nv 0 1 0\nf 1 2 3 4 5\nv 0.5 2 0\n") << QByteArray() << noShift << plain << false;
		QTest::newRow("negative_indices") << ("mtllib m.mtl\n" + Quad + "vt 0 0\nvt 1 0\nvt 1 1\nvt 0 1\nvn 0 0 1\nvn 0 1 0\nusemtl red\nf -4/-4/-2 -3/-3/-2 -2/-2/-1\nf 1/1/1 -2/-2/-1 -1/-1/-1\nv 5 5 5\nf -1 -2 -3\n") << Mtl << noShift << plain << false;
		QTest::newRow("index_formats") << (Quad + "vn 0 0 1\nf 01 002 3\nf 1//1 3//01 4//1\nf 1//1/9 2//1/9 3//1/9\nf +1 +2 +3\n") << QByteArray() << noShift << plain << false;
		QTest::newRow("polylines") << QByteArray("v 0 0 0\nv 1 0 0\nv 1 1 0\nl 1 2 3\nl 1/1 2/2\ng grp\nl 3 2\nl -1 -2 -3\n") << QByteArray() << noShift << plain << false;
		QTest::newRow("polylines_with_mesh") << (Quad + "f 1 2 3\nl 1 2 3 4 1\n") << QByteArray() << noShift << plain << false;
		QTest::newRow("groups") << (Quad + "f 1 2 3\ng a\nf 1 3 4\ng b c  d\nf 1 2 4\ng\nf 2 3 4\no obj\ng empty\ng replaced\nf 1 2 3\nf 1 3 4\n") << QByteArray() << noShift << plain << false;
		QTest::newRow("group_single") << (Quad + "g only\nf 1 2 3\n") << QByteArray() << noShift << plain << false;
		QTest::newRow("materials") << ("usemtl red\n" + Quad + "mtllib \"m.mtl\"\nf 1 2 3\nusemtl my material\nf 1 3 4\nusemtl  red \nf 1 2 4\nusemtl unknown\nf 2 3 4\nusemtl\nf 1 2 3\n  usemtl blue\nf 1 3 4\nusemtl\tblue\nf 1 2 3\n") << Mtl << noShift << plain << false;
		QTest::newRow("mtllib_missing") << ("mtllib nothere.mtl\n" + Quad + "vt 0 0\nusemtl red\nf 1/1 2/1 3/1\n") << QByteArray() << noShift << plain << false;
		QTest::newRow("mtllib_empty_name") << ("mtllib\n" + Quad + "f 1 2 3\n") << QByteArray() << noShift << plain << false;
		QTest::newRow("texcoords_without_material") << (Quad + "vt 0 0\nvt 1 0\nvt 1 1\nf 1/1 2/2 3/3\n") << QByteArray() << noShift << plain << false;
		QTest::newRow("texcoords_one_value") << ("mtllib m.mtl\n" + Quad + "vt 0.5\nvt 0.25 0.75 0.5\nusemtl red\nf 1/1 2/2 3/2\n") << Mtl << noShift << plain << false;
		QTest::newRow("texcoord_index_too_high") << ("mtllib m.mtl\n" + Quad + "vt 0 0\nusemtl red\nf 1/1 2/1 3/5\n") << Mtl << noShift << plain << false;
		QTest::newRow("texcoords_before_usemtl") << ("mtllib m.mtl\n" + Quad + "vt 0 0\nvt 1 1\nf 1/1 2/2 3/1\nusemtl red\nf 1/1 3/2 4/2\n") << Mtl << noShift << plain << false;
		QTest::newRow("normal_index_too_high") << (Quad + "vn 0 0 1\nf 1//1 2//1 3//4\n") << QByteArray() << noShift << plain << false;
		QTest::newRow("keywords") << QByteArray("V 9 9 9\nvp 1 2\ns 1\nv 0 0 0\nv 1 0 0\nv 1 1 0\nvtx 1\nvnx 1 2 3\nfoo 1 2 3\nfo 1 2\nlod 1 2\nusemtlx red\nmtllibx m.mtl\ncstype bezier\n") << QByteArray() << noShift << plain << false;
		QTest::newRow("malformed_warnings") << (Quad + "f 1 2\nl 1\nf 1 2 3\n") << QByteArray() << noShift << plain << false;
		QTest::newRow("only_polyline_vertices") << QByteArray("v 0 0 0\nv 1 0 0\nl 1 2\n") << QByteArray() << noShift << plain << false;

		// --- line structure
		QTest::newRow("continuation") << QByteArray("v 1 \\\n2 3\nv 4 5 \\\n\\\n6\nv 7 8 9\n# comment \\\nv 10 11 12\nf 1 \\\n2 3\nv 1 2 3\\\\\nv 4 4 4 \\") << QByteArray() << noShift << plain << false;
		QTest::newRow("continuation_eof_double") << QByteArray("v 1 2 3\nv 4 5 6\\\\") << QByteArray() << noShift << plain << false;
		QTest::newRow("crlf") << QByteArray("v 0 0 0\r\nv 1 0 0\r\n\r\nv 1 1 0\r\nf 1 2 3\r\n") << QByteArray() << noShift << plain << false;
		QTest::newRow("lone_cr") << QByteArray("v 0 0 0\nv 1\r0 0\nv 2 2 2\rv 3 3 3\n\r\nf 1 2 3\r") << QByteArray() << noShift << plain << false;
		QTest::newRow("lone_cr_before_crlf") << QByteArray("v 0 0 0\nv 1 1\r\r\n0\n") << QByteArray() << noShift << plain << false;
		QTest::newRow("cr_only_file") << QByteArray("v 0 0 0\rv 1 0 0\rv 1 1 0\rf 1 2 3\r") << QByteArray() << noShift << plain << false;
		QTest::newRow("no_final_newline") << QByteArray("v 0 0 0\nv 1 0 0\nv 1 1 0\nf 1 2 3") << QByteArray() << noShift << plain << false;
		QTest::newRow("crlf_continuation") << QByteArray("v 1 \\\r\n2 3\r\nv 4 5 6 \\\r\nv 7 8 9\r\n") << QByteArray() << noShift << plain << false;
		QTest::newRow("whitespace") << QByteArray("\tv\t1\t2\t3\n   v   4    5   6   \nv 7\x0b" "8\x0c" "9\nv\xC2\xA0" "1\xC2\xA0" "2\xC2\xA0" "3\nv\xE3\x80\x80" "4\xE2\x80\x83" "5\xE2\x80\xA8" "6\nv 0 0\xC2\x85" "1\nf 1 2 3\n") << QByteArray() << noShift << plain << false;
		QTest::newRow("invalid_utf8") << QByteArray("v 0 0 0\nv 1 0 0\nv 1 1 0\ng gr\xFF\xFEoup \xE2\x80\nv 1\xFF 2 3\nf 1 2 3\n") << QByteArray() << noShift << plain << false;
		QTest::newRow("nul_bytes") << QByteArray("v 0 0 0\nv 1 0 0\nv 1 1 0\ng a\0b\nv 1\0 2 3\nf 1 2 3\n", 46) << QByteArray() << noShift << plain << false;
		QTest::newRow("bom_utf8") << QByteArray("\xEF\xBB\xBFv 0 0 0\nv 1 0 0\nv 1 1 0\nf 1 2 3\n") << QByteArray() << noShift << plain << false;
		QTest::newRow("bom_utf8_twice") << QByteArray("\xEF\xBB\xBF\xEF\xBB\xBFv 9 9 9\nv 0 0 0\nv 1 0 0\nv 1 1 0\nf 1 2 3\n") << QByteArray() << noShift << plain << false;
		QTest::newRow("trailing_incomplete_utf8") << QByteArray("v 0 0 0\nv 1 0 0\nv 1 1 0\nf 1 2 3\nv 1 2 3\xE3") << QByteArray() << noShift << plain << false;
		QTest::newRow("trailing_invalid_byte") << QByteArray("v 0 0 0\nv 1 0 0\nv 1 1 0\nf 1 2 3\nv 1 2 3\xFF") << QByteArray() << noShift << plain << false;
		QTest::newRow("bom_utf8_second_line") << QByteArray("v 0 0 0\n\xEF\xBB\xBFv 1 0 0\nv 1 1 0\nv 2 2 2\nf 1 2 3\n") << QByteArray() << noShift << plain << false;
		QTest::newRow("utf16le_bom") << Utf16LE("v 0 0 0\nv 1 0 0\nv 1 1 0\ng \xC3\xA9t\xC3\xA9\nf 1 2 3\n") << QByteArray() << noShift << plain << false;
		QTest::newRow("unicode_names") << ("mtllib m.mtl\n" + Quad + "g gr\xC3\xBCn \xE2\x82\xAC\nusemtl my material\nf 1 2 3\n") << Mtl << noShift << plain << false;

		// --- numbers
		QTest::newRow("numbers") << QByteArray("mtllib m.mtl\nv 0 0 0\n"
		                                       "v +1 .5 5.\nv -0 +0 -0.0\nv 1e3 1E-3 1e+3\nv +.5e-1 -.5 00001.5\n"
		                                       "v 0x10 1,5 1.5x\nv inf -inf nan\nv -nan infinity INF\nv 1e400 -1e400 1e-400\n"
		                                       "v 4.9e-324 2.2250738585072011e-308 1.7976931348623159e308\nv 1e 1e+ e5\nv - + .\n"
		                                       "v 0.1 0.2 0.30000000000000004\nv 123456789012345678901234567890 9007199254740993 3.4028236e38\n"
		                                       "vt 3.4028235e38 3.4028236e38\nvt 1e-46 1.4e-45\nvt 7e-46 16777217\nvt -1e400 nan\nvt 0.1 x\n"
		                                       "vn 0.6 0.8 0\nvn 1e-3 0 1\nvn +1 -0 .0\nvn 1e400 0 0\n"
		                                       "usemtl red\nf 1/1/1 2/2/2 3/3/3\n")
		                         << Mtl << noShift << plain << false;
		QTest::newRow("numbers_random") << RandomNumbersFile() << Mtl << noShift << plain << true;
		QTest::newRow("global_shift") << QByteArray("v 1000000000.125 2000000000.5 3\nv 1000000001 2000000001 4\nv 1000000000 2000000002 5\nf 1 2 3\n") << QByteArray() << autoShift << plain << false;
		QTest::newRow("big_coordinates_no_shift") << QByteArray("v 1000000000.125 2000000000.5 3\nv 1000000001 2000000001 4\nv 1000000000 2000000002 5\nf 1 2 3\n") << QByteArray() << noShift << plain << false;

		// --- errors (the load stops)
		QTest::newRow("error_vertex_too_few") << QByteArray("v 0 0 0\nv 1 2\nv 3 3 3\n") << QByteArray() << noShift << plain << false;
		QTest::newRow("error_texcoord_alone") << QByteArray("v 0 0 0\nvt\n") << QByteArray() << noShift << plain << false;
		QTest::newRow("error_normal_too_few") << QByteArray("v 0 0 0\nvn 1 2\n") << QByteArray() << noShift << plain << false;
		QTest::newRow("error_face_zero_index") << (Quad + "f 0 1 2\n") << QByteArray() << noShift << plain << false;
		QTest::newRow("error_face_index_too_high") << (Quad + "f 1 2 9\n") << QByteArray() << noShift << plain << false;
		QTest::newRow("error_face_relative_too_far") << (Quad + "f -9 1 2\n") << QByteArray() << noShift << plain << false;
		QTest::newRow("error_face_empty_vertex") << (Quad + "f 1 /2 3\n") << QByteArray() << noShift << plain << false;
		QTest::newRow("error_face_int_overflow") << (Quad + "f 1 2 99999999999\n") << QByteArray() << noShift << plain << false;
		QTest::newRow("error_face_garbage_index") << (Quad + "f 1 2 3x\n") << QByteArray() << noShift << plain << false;
		QTest::newRow("error_polyline_bad_index") << QByteArray("v 0 0 0\nv 1 1 1\nl 1 0\n") << QByteArray() << noShift << plain << false;
		QTest::newRow("error_polyline_empty_vertex") << QByteArray("v 0 0 0\nv 1 1 1\nl 1 /2\n") << QByteArray() << noShift << plain << false;
		QTest::newRow("error_texcoord_relative_too_far") << ("mtllib m.mtl\n" + Quad + "vt 0 0\nusemtl red\nf 1/-5 2/1 3/1\n") << Mtl << noShift << plain << false;
		QTest::newRow("error_normal_relative_too_far") << (Quad + "vn 0 0 1\nf 1//1 2//-3 3//1\n") << QByteArray() << noShift << plain << false;

		// --- progress dialog and cancel
		QTest::newRow("grid_plain") << GridFile() << Mtl << noShift << plain << true;
		QTest::newRow("grid_progress") << GridFile() << Mtl << noShift << static_cast<int>(Run::Progress) << true;
		QTest::newRow("grid_cancel") << GridFile() << Mtl << noShift << static_cast<int>(Run::Cancel) << false;
	}

	void golden()
	{
		QFETCH(QByteArray, obj);
		QFETCH(QByteArray, mtl);
		QFETCH(int, shiftMode);
		QFETCH(int, run);
		QFETCH(bool, digest);

		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString filename = dir.filePath("model.obj");
		{
			QFile file(filename);
			QVERIFY(file.open(QFile::WriteOnly));
			QCOMPARE(file.write(obj), static_cast<qint64>(obj.size()));
		}
		if (!mtl.isEmpty())
		{
			QFile file(dir.filePath("m.mtl"));
			QVERIFY(file.open(QFile::WriteOnly));
			QCOMPARE(file.write(mtl), static_cast<qint64>(mtl.size()));
		}

		std::unique_ptr<QWidget> parent;
		if (run != static_cast<int>(Run::Plain))
		{
			parent = std::make_unique<QWidget>();
		}
		if (run == static_cast<int>(Run::Cancel))
		{
			// the loader runs the event loop every 2048 lines: the first pass cancels its progress dialog
			QWidget* p = parent.get();
			QTimer::singleShot(0, p, [p]()
			                   {
				                   for (QProgressDialog* dlg : p->findChildren<QProgressDialog*>())
				                   {
					                   dlg->cancel();
				                   }
			                   });
		}

		s_log.messages.clear();
		ObjFilter                    filter;
		ccHObject                    container;
		FileIOFilter::LoadParameters params;
		CCVector3d                   shift(0, 0, 0);
		bool                         shiftEnabled = false;
		params.alwaysDisplayLoadDialog            = false;
		params.shiftHandlingMode                  = static_cast<ccGlobalShiftManager::Mode>(shiftMode);
		params._coordinatesShiftEnabled           = &shiftEnabled;
		params._coordinatesShift                  = &shift;
		params.parentWidget                       = parent.get();
		const CC_FILE_ERROR result                = filter.loadFile(filename, container, params);

		QStringList text;
		text << QString("result=%1").arg(static_cast<int>(result));
		text << QString("shiftEnabled=%1 shift=(%2 %3 %4)").arg(shiftEnabled).arg(Hex(shift.x), Hex(shift.y), Hex(shift.z));
		text << "log:";
		const QString dirPath = QDir(dir.path()).absolutePath();
		for (QString m : s_log.messages)
		{
			m.replace(dirPath, "<dir>");
			m.replace(QDir::toNativeSeparators(dirPath), "<dir>");
			text << "  " + m;
		}
		text << "entities:";
		for (unsigned i = 0; i < container.getChildrenNumber(); ++i)
		{
			Describe(container.getChild(i), "  ", text);
		}
		QByteArray description = text.join('\n').toUtf8() + '\n';
		if (digest)
		{
			description = QString("lines=%1 sha256=%2\n").arg(text.size()).arg(QString::fromLatin1(QCryptographicHash::hash(description, QCryptographicHash::Sha256).toHex())).toUtf8();
		}

		const QString snapshot = QString(OBJ_GOLDEN_DIR) + "/" + QTest::currentDataTag() + ".txt";
		// a checkout may turn the line ends of a snapshot into CRLF (.gitattributes: text=auto): a description has no CR
		QVERIFY2(!description.contains('\r'), "a description must not contain a CR (escape it)");
		if (qgetenv("CC_OBJ_GOLDEN_WRITE") == "1")
		{
			QFile file(snapshot);
			QVERIFY(file.open(QFile::WriteOnly));
			file.write(description);
			return;
		}
		QFile file(snapshot);
		QVERIFY2(file.open(QFile::ReadOnly), qPrintable("no snapshot " + snapshot));
		const QByteArray expected = file.readAll().replace("\r\n", "\n");
		if (expected != description)
		{
			// the first line that differs
			const QList<QByteArray> e = expected.split('\n');
			const QList<QByteArray> a = description.split('\n');
			for (qsizetype i = 0; i < std::max(e.size(), a.size()); ++i)
			{
				const QByteArray el = (i < e.size() ? e[i] : QByteArray("<none>"));
				const QByteArray al = (i < a.size() ? a[i] : QByteArray("<none>"));
				if (el != al)
				{
					QFAIL(qPrintable(QString("line %1 differs\n  expected: %2\n  actual:   %3").arg(i + 1).arg(QString::fromUtf8(el), QString::fromUtf8(al))));
				}
			}
		}
	}
};

QTEST_MAIN(TestObjGolden)
#include "TestObjGolden.moc"
