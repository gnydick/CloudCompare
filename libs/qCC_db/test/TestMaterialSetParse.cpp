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

// MTL texture paths: absolute, relative, and absolute from another machine (#186). No GL.

// qCC_db
#include <ccMaterial.h>
#include <ccMaterialSet.h>

// Qt
#include <QDir>
#include <QFile>
#include <QImage>
#include <QObject>
#include <QTemporaryDir>
#include <QTest>
#include <QTextStream>

class TestMaterialSetParse : public QObject
{
	Q_OBJECT

	//! Writes a 2 x 2 PNG
	static bool WriteImage(const QString& path)
	{
		QImage image(2, 2, QImage::Format_RGB32);
		image.fill(qRgb(200, 60, 30));
		return image.save(path, "PNG");
	}

	//! Writes an MTL with one material whose map_Kd line is 'mapKd'
	static bool WriteMtl(const QString& path, const QString& mapKd)
	{
		QFile file(path);
		if (!file.open(QFile::WriteOnly | QFile::Text))
		{
			return false;
		}
		QTextStream stream(&file);
		stream << "newmtl Material.001\n";
		stream << "Kd 0.8 0.8 0.8\n";
		stream << "map_Kd " << mapKd << "\n";
		return true;
	}

	//! Parses 'mtlName' in 'mtlDir'; returns the one material, or null
	static ccMaterial::CShared Parse(const QString& mtlDir, const QString& mtlName, QStringList& errors)
	{
		ccMaterialSet materials("test");
		if (!ccMaterialSet::ParseMTL(mtlDir, mtlName, materials, errors) || materials.size() != 1)
		{
			return {};
		}
		return materials.front();
	}

  private slots:
	void absolutePathElsewhereLoads()
	{
		QTemporaryDir mtlDir;
		QTemporaryDir imageDir;
		QVERIFY(mtlDir.isValid() && imageDir.isValid());
		// a space in the name, as in the owner's file
		const QString imagePath = imageDir.path() + "/burned image.png";
		QVERIFY(WriteImage(imagePath));
		QVERIFY(WriteMtl(mtlDir.path() + "/a.mtl", imagePath));

		QStringList errors;
		auto        material = Parse(mtlDir.path(), "a.mtl", errors);
		QVERIFY(material);
		QVERIFY2(errors.isEmpty(), qPrintable(errors.join("; ")));
		QVERIFY(material->hasTexture());
	}

	void absoluteBackslashPathLoads()
	{
		QTemporaryDir mtlDir;
		QTemporaryDir imageDir;
		QVERIFY(mtlDir.isValid() && imageDir.isValid());
		const QString imagePath = imageDir.path() + "/b.png";
		QVERIFY(WriteImage(imagePath));
		QVERIFY(WriteMtl(mtlDir.path() + "/b.mtl", QDir::toNativeSeparators(imagePath)));

		QStringList errors;
		auto        material = Parse(mtlDir.path(), "b.mtl", errors);
		QVERIFY(material);
		QVERIFY2(errors.isEmpty(), qPrintable(errors.join("; ")));
		QVERIFY(material->hasTexture());
	}

	void absolutePathFromOtherMachineFallsBackToMtlFolder()
	{
		QTemporaryDir mtlDir;
		QVERIFY(mtlDir.isValid());
		QVERIFY(WriteImage(mtlDir.path() + "/c.png"));
		// a drive letter path that does not exist here
		QVERIFY(WriteMtl(mtlDir.path() + "/c.mtl", "Q:/no/such/folder/c.png"));

		QStringList errors;
		auto        material = Parse(mtlDir.path(), "c.mtl", errors);
		QVERIFY(material);
		QVERIFY2(errors.isEmpty(), qPrintable(errors.join("; ")));
		QVERIFY(material->hasTexture());
	}

	void relativePathLoads()
	{
		QTemporaryDir mtlDir;
		QVERIFY(mtlDir.isValid());
		QVERIFY(QDir(mtlDir.path()).mkdir("tex"));
		QVERIFY(WriteImage(mtlDir.path() + "/tex/d.png"));
		QVERIFY(WriteMtl(mtlDir.path() + "/d.mtl", "tex/d.png"));

		QStringList errors;
		auto        material = Parse(mtlDir.path(), "d.mtl", errors);
		QVERIFY(material);
		QVERIFY2(errors.isEmpty(), qPrintable(errors.join("; ")));
		QVERIFY(material->hasTexture());
	}

	void missingTextureReportsTheTriedPath()
	{
		QTemporaryDir mtlDir;
		QVERIFY(mtlDir.isValid());
		QVERIFY(WriteMtl(mtlDir.path() + "/e.mtl", "Q:/no/such/folder/e.png"));

		QStringList errors;
		auto        material = Parse(mtlDir.path(), "e.mtl", errors);
		QVERIFY(material);
		QVERIFY(!material->hasTexture());
		QCOMPARE(errors.size(), 1);
		// the absolute path is reported as written, not glued to the MTL folder
		QVERIFY2(!errors.front().contains(mtlDir.path() + "/Q:"), qPrintable(errors.front()));
	}
};

QTEST_MAIN(TestMaterialSetParse)
#include "TestMaterialSetParse.moc"
