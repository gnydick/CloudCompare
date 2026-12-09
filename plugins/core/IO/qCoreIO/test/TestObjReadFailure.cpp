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

//! The OBJ loader when its file fails or gets shorter during the load (#188, review finding M1)
/** A read error, or a file made shorter by another process, must not crash the application. As with the reader before
    #188 (QTextStream: a short read ends the text), the load uses what was read: its result, log and entities equal the
    load of a file that holds only the bytes read.
    The device is injected (FailingDevice, ObjFilter::loadDevice): no real disk failure is needed.
**/

// Local
#include "FailingDevice.h"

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
#include <ccUtf8File.h>

// qCC_io
#include <FileIOFilter.h>

// Qt
#include <QCryptographicHash>
#include <QFile>
#include <QTemporaryDir>
#include <QTest>

// System
#include <vector>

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

	//! A textured grid (v, vt, vn, 'f v/vt/vn'), a group and polylines: about 5 MB, several blocks of the reader
	QByteArray GridObj()
	{
		const int  side = 180;
		QByteArray obj  = "mtllib m.mtl\no grid\n";
		for (int y = 0; y < side; ++y)
		{
			for (int x = 0; x < side; ++x)
			{
				obj += QByteArray("v ") + QByteArray::number(x * 0.25, 'f', 6) + ' ' + QByteArray::number(y * 0.25, 'f', 6) + ' ' + QByteArray::number((x * y) % 7 * 0.1, 'f', 6) + '\n';
			}
		}
		for (int y = 0; y < side; ++y)
		{
			for (int x = 0; x < side; ++x)
			{
				obj += QByteArray("vt ") + QByteArray::number(x / double(side), 'f', 6) + ' ' + QByteArray::number(y / double(side), 'f', 6) + '\n';
			}
		}
		for (int i = 0; i < side * side; ++i)
		{
			obj += "vn 0.000000 0.000000 1.000000\n";
		}
		obj += "usemtl red\n";
		for (int y = 0; y + 1 < side; ++y)
		{
			if (y == side / 2)
			{
				obj += "g second half\nusemtl blue\n";
			}
			for (int x = 0; x + 1 < side; ++x)
			{
				const QByteArray a = QByteArray::number(y * side + x + 1);
				const QByteArray b = QByteArray::number(y * side + x + 2);
				const QByteArray c = QByteArray::number((y + 1) * side + x + 2);
				const QByteArray d = QByteArray::number((y + 1) * side + x + 1);
				obj += "f " + a + '/' + a + '/' + a + ' ' + b + '/' + b + '/' + b + ' ' + c + '/' + c + '/' + c + '\n';
				obj += "f " + a + '/' + a + '/' + a + ' ' + c + '/' + c + '/' + c + ' ' + d + '/' + d + '/' + d + '\n';
			}
		}
		obj += "l 1 2 3 4\nl 5 6 7\n";
		return obj;
	}

	const QByteArray Mtl = "newmtl red\nKd 1 0 0\nnewmtl blue\nKd 0 0 1\n";

	QByteArray Hash(const void* data, std::size_t size)
	{
		return QCryptographicHash::hash(QByteArrayView(static_cast<const char*>(data), static_cast<qsizetype>(size)), QCryptographicHash::Sha256).toHex().left(16);
	}

	//! Every value of an entity that the loader sets, as a digest (equal digests: equal loads)
	void Describe(ccHObject* e, QStringList& out)
	{
		QString line = QString("%1 '%2'").arg(static_cast<qulonglong>(e->getClassID())).arg(e->getName());
		if (e->isA(CC_TYPES::POINT_CLOUD))
		{
			ccPointCloud*          cloud = static_cast<ccPointCloud*>(e);
			std::vector<CCVector3> points;
			for (unsigned i = 0; i < cloud->size(); ++i)
			{
				points.push_back(*cloud->getPoint(i));
			}
			line += QString(" points=%1 %2 normals=%3 shift=%4,%5,%6")
			            .arg(cloud->size())
			            .arg(QString::fromLatin1(Hash(points.data(), points.size() * sizeof(CCVector3))))
			            .arg(cloud->hasNormals())
			            .arg(cloud->getGlobalShift().x)
			            .arg(cloud->getGlobalShift().y)
			            .arg(cloud->getGlobalShift().z);
			if (cloud->hasNormals())
			{
				std::vector<CCVector3> normals;
				for (unsigned i = 0; i < cloud->size(); ++i)
				{
					normals.push_back(cloud->getPointNormal(i));
				}
				line += " " + QString::fromLatin1(Hash(normals.data(), normals.size() * sizeof(CCVector3)));
			}
		}
		else if (e->isKindOf(CC_TYPES::MESH))
		{
			ccGenericMesh*   mesh = static_cast<ccGenericMesh*>(e);
			std::vector<int> values;
			for (unsigned i = 0; i < mesh->size(); ++i)
			{
				const CCCoreLib::VerticesIndexes* t = mesh->getTriangleVertIndexes(i);
				values.insert(values.end(), {static_cast<int>(t->i1), static_cast<int>(t->i2), static_cast<int>(t->i3)});
				int a = 0, b = 0, c = 0;
				if (mesh->hasTriNormals())
				{
					mesh->getTriangleNormalIndexes(i, a, b, c);
					values.insert(values.end(), {a, b, c});
				}
				if (mesh->hasTextures())
				{
					mesh->getTriangleTexCoordinatesIndexes(i, a, b, c);
					values.insert(values.end(), {a, b, c});
				}
				if (mesh->hasMaterials())
				{
					values.push_back(mesh->getTriangleMtlIndex(i));
				}
			}
			line += QString(" triangles=%1 %2 triNormals=%3 textures=%4 materials=%5")
			            .arg(mesh->size())
			            .arg(QString::fromLatin1(Hash(values.data(), values.size() * sizeof(int))))
			            .arg(mesh->hasTriNormals())
			            .arg(mesh->hasTextures())
			            .arg(mesh->hasMaterials());
			if (const ccMaterialSet::Shared materials = mesh->getMaterialSet())
			{
				for (const ccMaterial::CShared& m : *materials)
				{
					line += " " + m->getName();
				}
			}
			if (const TextureCoordsContainer::Shared tc = mesh->getTexCoordinatesTable())
			{
				line += QString(" texCoords=%1 %2").arg(tc->currentSize()).arg(QString::fromLatin1(Hash(tc->data(), tc->currentSize() * sizeof(TexCoords2D))));
			}
		}
		else if (e->isA(CC_TYPES::POLY_LINE))
		{
			ccPolyline*           polyline = static_cast<ccPolyline*>(e);
			std::vector<unsigned> indexes;
			for (unsigned i = 0; i < polyline->size(); ++i)
			{
				indexes.push_back(polyline->getPointGlobalIndex(i));
			}
			line += QString(" vertices=%1 %2").arg(polyline->size()).arg(QString::fromLatin1(Hash(indexes.data(), indexes.size() * sizeof(unsigned))));
		}
		out << line;
		for (unsigned i = 0; i < e->getChildrenNumber(); ++i)
		{
			Describe(e->getChild(i), out);
		}
	}

	//! Loads the text that 'device' gives, with 'filename' as the name of the file; the result, the log and the entities
	QStringList Load(QIODevice& device, const QString& filename)
	{
		s_log.messages.clear();
		ObjFilter                    filter;
		ccHObject                    container;
		FileIOFilter::LoadParameters params;
		CCVector3d                   shift(0, 0, 0);
		bool                         shiftEnabled = false;
		params.alwaysDisplayLoadDialog            = false;
		params.shiftHandlingMode                  = ccGlobalShiftManager::Mode::NO_DIALOG;
		params._coordinatesShiftEnabled           = &shiftEnabled;
		params._coordinatesShift                  = &shift;
		params.parentWidget                       = nullptr;
		const CC_FILE_ERROR result                = filter.loadDevice(device, filename, container, params).error;

		QStringList out;
		out << QString("result=%1").arg(static_cast<int>(result));
		out << s_log.messages;
		for (unsigned i = 0; i < container.getChildrenNumber(); ++i)
		{
			Describe(container.getChild(i), out);
		}
		return out;
	}

	//! The load of a file that holds only the first 'size' bytes of 'obj' (the MTL file beside it)
	QStringList LoadPrefix(const QByteArray& obj, qint64 size, const QString& filename)
	{
		{
			QFile file(filename);
			if (!file.open(QFile::WriteOnly) || file.write(obj.left(size)) != size)
			{
				return {"cannot write " + filename};
			}
		}
		QFile file(filename);
		if (!file.open(QFile::ReadOnly))
		{
			return {"cannot read " + filename};
		}
		return Load(file, filename);
	}
} // namespace

class TestObjReadFailure : public QObject
{
	Q_OBJECT

  private slots:
	void initTestCase()
	{
		ccLog::RegisterInstance(&s_log);
		ccLog::SetVerbosityLevel(ccLog::LOG_VERBOSE);
	}

	void cleanupTestCase()
	{
		ccLog::RegisterInstance(nullptr);
	}

	void partialLoad_data()
	{
		QTest::addColumn<qint64>("stopAt");
		QTest::addColumn<int>("stop");

		const QByteArray obj   = GridObj();
		const qint64     block = static_cast<qint64>(ccUtf8BlockReader::DefaultBlockSize);
		const qint64     faces = obj.indexOf("f ");
		const qint64     group = obj.indexOf("g second half");
		struct Cut
		{
			const char* name;
			qint64      at;
		};
		const Cut cuts[] = {
		    {"start", 0},
		    {"in mtllib", 3},
		    {"mid vertex line", obj.indexOf("v ", 1000) + 4},
		    {"after vertex line", obj.indexOf('\n', 1000) + 1},
		    {"block end - 1", block - 1},
		    {"block end", block},
		    {"block end + 1", block + 1},
		    {"in texcoords", obj.indexOf("vt ") + 5000},
		    {"in normals", obj.indexOf("vn ") + 5003},
		    {"mid face line", faces + 30},
		    {"in group line", group + 5},
		    {"second block of faces", faces + 3 * block / 2},
		    {"before polylines", obj.indexOf("l 1 2") + 4},
		    {"end - 1", obj.size() - 1},
		    {"whole file", obj.size()},
		};
		for (const Cut& cut : cuts)
		{
			QTest::addRow("%s, read error", cut.name) << cut.at << static_cast<int>(FailingDevice::Stop::Error);
			QTest::addRow("%s, file shorter", cut.name) << cut.at << static_cast<int>(FailingDevice::Stop::End);
		}
	}

	// the load stops where the reading stops, with the result of a file that holds the bytes read
	void partialLoad()
	{
		QFETCH(qint64, stopAt);
		QFETCH(int, stop);

		static const QByteArray obj = GridObj();
		QVERIFY(obj.size() > 4 * static_cast<qint64>(ccUtf8BlockReader::DefaultBlockSize)); // several blocks

		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		{
			QFile file(dir.filePath("m.mtl"));
			QVERIFY(file.open(QFile::WriteOnly));
			QCOMPARE(file.write(Mtl), static_cast<qint64>(Mtl.size()));
		}
		const QString filename = dir.filePath("model.obj");

		const QStringList expected = LoadPrefix(obj, stopAt, filename);

		// pieces: the reads of the device do not end at the block ends
		FailingDevice     device(obj, stopAt, static_cast<FailingDevice::Stop>(stop), {65536, 1000, 333333});
		const QStringList actual = Load(device, filename);

		QCOMPARE(actual.join('\n'), expected.join('\n'));
	}

	// positive control: one byte more or less is a different load (the comparison sees a partial line)
	void control()
	{
		const QByteArray obj    = GridObj();
		const qint64     stopAt = obj.indexOf("f ") + 30;

		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		{
			QFile file(dir.filePath("m.mtl"));
			QVERIFY(file.open(QFile::WriteOnly));
			QCOMPARE(file.write(Mtl), static_cast<qint64>(Mtl.size()));
		}
		const QString filename = dir.filePath("model.obj");

		FailingDevice     device(obj, stopAt, FailingDevice::Stop::Error);
		const QStringList partial = Load(device, filename);
		QVERIFY(partial.join('\n') != LoadPrefix(obj, stopAt - 4, filename).join('\n'));

		// the partial load has points and triangles, fewer than the whole file
		FailingDevice     whole(obj, obj.size(), FailingDevice::Stop::End);
		const QStringList all = Load(whole, filename);
		QVERIFY(partial.join('\n') != all.join('\n'));
		QVERIFY(partial.first() == "result=0");
		QVERIFY(partial.join('\n').contains("triangles="));
	}
};

QTEST_MAIN(TestObjReadFailure)
#include "TestObjReadFailure.moc"
