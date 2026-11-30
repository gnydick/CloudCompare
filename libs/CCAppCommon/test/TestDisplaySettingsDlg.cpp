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

// Display settings: the GPU memory budget (#71, #112) and the focus on the selection (#112)
// The dialog tests need no GL. The text of the automatic value needs a current context.
// No image is drawn, so no view is set (view rule: draw tests only).

// CCAppCommon
#include <ccDisplaySettingsDlg.h>

// qCC_glWindow
#include <ccGuiParameters.h>

// qCC_db
#include <ccGLDrawContext.h>

// qCC_db tests
#include <GLTestHarness.h>

// Qt
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QPushButton>
#include <QSettings>
#include <QTemporaryDir>
#include <QTest>

// System
#include <limits>

namespace
{
	constexpr quint64 GiB = 1ull << 30;

	//! The settings that the test writes (QSettings) go to 'dir', not to the store of the user
	bool IsolateSettings(const QTemporaryDir& dir)
	{
		if (!dir.isValid())
		{
			return false;
		}
		QCoreApplication::setOrganizationName("CCTestDisplaySettingsDlg");
		QCoreApplication::setApplicationName("TestDisplaySettingsDlg");
		QSettings::setDefaultFormat(QSettings::IniFormat);
		QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir.path());
		return QDir::fromNativeSeparators(QSettings().fileName()).startsWith(QDir::fromNativeSeparators(dir.path()));
	}

	//! The dialog with the application style list emptied: apply() then never calls the application object (a plain QApplication here)
	struct Dialog
	{
		ccDisplaySettingsDlg dlg{nullptr};
		QDoubleSpinBox*      spin  = nullptr;
		QDoubleSpinBox*      movingSpin = nullptr;
		QDoubleSpinBox*      movingMeshSpin = nullptr;
		QPushButton*         apply = nullptr;

		Dialog()
		{
			spin  = dlg.findChild<QDoubleSpinBox*>("cloudGPUBudgetDoubleSpinBox");
			movingSpin = dlg.findChild<QDoubleSpinBox*>("movingPointCountDoubleSpinBox");
			movingMeshSpin = dlg.findChild<QDoubleSpinBox*>("movingMeshTriangleCountSpinBox");
			apply      = dlg.findChild<QPushButton*>("applyButton");
			if (QComboBox* style = dlg.findChild<QComboBox*>("appStyleComboBox"))
			{
				style->clear();
			}
		}
	};
} // namespace

class TestDisplaySettingsDlg : public QObject
{
	Q_OBJECT

  private:
	QTemporaryDir      m_settingsDir;
	ccGui::ParamStruct m_saved;

  private Q_SLOTS:
	void initTestCase()
	{
		QVERIFY(IsolateSettings(m_settingsDir));
		m_saved = ccGui::Parameters();
	}

	void cleanup()
	{
		ccGui::Set(m_saved);
	}

	void budgetDefaultIsAutomatic()
	{
		ccGui::ParamStruct params;
		QCOMPARE(params.cloudGPUBudgetBytes, quint64(0));
		params.cloudGPUBudgetBytes = 3 * GiB;
		params.reset();
		QCOMPARE(params.cloudGPUBudgetBytes, quint64(0));
	}

	void budgetPersists()
	{
		ccGui::ParamStruct params;
		params.cloudGPUBudgetBytes = 6 * GiB;
		params.toPersistentSettings();

		ccGui::ParamStruct loaded;
		loaded.fromPersistentSettings();
		QCOMPARE(loaded.cloudGPUBudgetBytes, 6 * GiB);

		// a value above 32 bits is not truncated
		params.cloudGPUBudgetBytes = 1000 * GiB;
		params.toPersistentSettings();
		loaded.fromPersistentSettings();
		QCOMPARE(loaded.cloudGPUBudgetBytes, 1000 * GiB);

		// the key is "cloudGPUBudget" in the group OpenGL
		QSettings settings;
		settings.beginGroup("OpenGL");
		QCOMPARE(settings.value("cloudGPUBudget").toULongLong(), 1000 * GiB);
	}

	void movingPointCountDefault()
	{
		QCOMPARE(ccGui::ParamStruct().movingCloudPointCount, 400000000u);
	}

	void movingPointCountPersists()
	{
		ccGui::ParamStruct params;
		params.movingCloudPointCount = 12000000;
		params.toPersistentSettings();

		ccGui::ParamStruct loaded;
		loaded.fromPersistentSettings();
		QCOMPARE(loaded.movingCloudPointCount, 12000000u);

		// the key is "movingCloudPointCount" in the group OpenGL
		QSettings settings;
		settings.beginGroup("OpenGL");
		QCOMPARE(settings.value("movingCloudPointCount").toUInt(), 12000000u);
	}

	void dialogShowsAndAppliesMovingPointCount()
	{
		ccGui::ParamStruct params    = ccGui::Parameters();
		params.movingCloudPointCount = 12000000;
		ccGui::Set(params);

		Dialog d;
		QVERIFY(d.movingSpin && d.apply);
		QCOMPARE(d.movingSpin->value(), 12.0);
		QCOMPARE(d.movingSpin->suffix(), QString(" M. points"));
		QCOMPARE(d.movingSpin->decimals(), 1);
		QCOMPARE(d.movingSpin->minimum(), 0.1);
		QCOMPARE(d.movingSpin->maximum(), 10000.0);

		d.movingSpin->setValue(3.5);
		d.apply->click();
		QCOMPARE(ccGui::Parameters().movingCloudPointCount, 3500000u);
	}

	void dialogClampsMovingPointCountWithoutWrap()
	{
		const unsigned maxUnsigned = std::numeric_limits<unsigned>::max();
		Dialog         d;
		QVERIFY(d.movingSpin && d.apply);
		d.movingSpin->setValue(5000.0); // 5e9 does not fit 32 bits
		d.apply->click();
		QCOMPARE(ccGui::Parameters().movingCloudPointCount, maxUnsigned);
		d.movingSpin->setValue(10000.0);
		d.apply->click();
		QCOMPARE(ccGui::Parameters().movingCloudPointCount, maxUnsigned);
	}

	void movingPointCountLoadIsSanitised()
	{
		const unsigned maxUnsigned = std::numeric_limits<unsigned>::max();
		const auto     loadWith    = [](const QVariant& value)
		{
			{
				QSettings settings;
				settings.beginGroup("OpenGL");
				settings.setValue("movingCloudPointCount", value);
			}
			ccGui::ParamStruct loaded;
			loaded.fromPersistentSettings();
			return loaded.movingCloudPointCount;
		};
		QCOMPARE(loadWith(0), 100000u);
		QCOMPARE(loadWith(5), 100000u);
		QCOMPARE(loadWith(QVariant::fromValue<qulonglong>(5000000000ull)), maxUnsigned);
		QCOMPARE(loadWith(QString("garbage")), 400000000u);
		QCOMPARE(loadWith(12000000), 12000000u);
	}

	void movingMeshTriangleCountDefault()
	{
		QCOMPARE(ccGui::ParamStruct().movingMeshTriangleCount, 100000000u);
		QCOMPARE(ccGLDefaultMovingMeshTriangleCount, 100000000u);
		QCOMPARE(ccGLDrawContext().movingMeshTriangleCount, 100000000u);
	}

	void movingMeshTriangleCountPersists()
	{
		ccGui::ParamStruct params;
		params.movingMeshTriangleCount = 12000000;
		params.toPersistentSettings();

		ccGui::ParamStruct loaded;
		loaded.fromPersistentSettings();
		QCOMPARE(loaded.movingMeshTriangleCount, 12000000u);

		// the key is "movingMeshTriangleCount" in the group OpenGL
		QSettings settings;
		settings.beginGroup("OpenGL");
		QCOMPARE(settings.value("movingMeshTriangleCount").toUInt(), 12000000u);
	}

	void movingMeshTriangleCountClamps()
	{
		const unsigned maxUnsigned = std::numeric_limits<unsigned>::max();
		QCOMPARE(ccGui::ParamStruct::ClampMovingMeshTriangleCount(0), 100000u);
		QCOMPARE(ccGui::ParamStruct::ClampMovingMeshTriangleCount(5), 100000u);
		QCOMPARE(ccGui::ParamStruct::ClampMovingMeshTriangleCount(5000000000ull), maxUnsigned);

		const auto loadWith = [](const QVariant& value)
		{
			{
				QSettings settings;
				settings.beginGroup("OpenGL");
				settings.setValue("movingMeshTriangleCount", value);
			}
			ccGui::ParamStruct loaded;
			loaded.fromPersistentSettings();
			return loaded.movingMeshTriangleCount;
		};
		QCOMPARE(loadWith(0), 100000u);
		QCOMPARE(loadWith(QVariant::fromValue<qulonglong>(5000000000ull)), maxUnsigned);
		QCOMPARE(loadWith(QString("garbage")), 100000000u);
		QCOMPARE(loadWith(12000000), 12000000u);
	}

	void dialogAppliesMovingMeshTriangleCount()
	{
		ccGui::ParamStruct params      = ccGui::Parameters();
		params.movingMeshTriangleCount = 12000000;
		ccGui::Set(params);

		Dialog d;
		QVERIFY(d.movingMeshSpin && d.apply);
		QCOMPARE(d.movingMeshSpin->value(), 12.0);
		QCOMPARE(d.movingMeshSpin->suffix(), QString(" M. triangles"));
		QCOMPARE(d.movingMeshSpin->decimals(), 1);
		QCOMPARE(d.movingMeshSpin->minimum(), 0.1);
		QCOMPARE(d.movingMeshSpin->maximum(), 10000.0);

		d.movingMeshSpin->setValue(3.5);
		d.apply->click();
		QCOMPARE(ccGui::Parameters().movingMeshTriangleCount, 3500000u);

		d.movingMeshSpin->setValue(5000.0); // 5e9 does not fit 32 bits
		d.apply->click();
		QCOMPARE(ccGui::Parameters().movingMeshTriangleCount, std::numeric_limits<unsigned>::max());
	}

	void dialogShowsAutomaticAtZero()
	{
		Dialog d;
		QVERIFY(d.spin);
		QCOMPARE(d.spin->value(), 0.0);
		QVERIFY(d.spin->specialValueText().startsWith("Automatic", Qt::CaseInsensitive));
		QCOMPARE(d.spin->text(), d.spin->specialValueText());
		QCOMPARE(d.spin->suffix(), QString(" GiB"));
		QCOMPARE(d.spin->decimals(), 1);
		QCOMPARE(d.spin->minimum(), 0.0);
		QCOMPARE(d.spin->maximum(), 1024.0);
	}

	void dialogShowsStoredBudget()
	{
		ccGui::ParamStruct params  = ccGui::Parameters();
		params.cloudGPUBudgetBytes = 6 * GiB;
		ccGui::Set(params);
		Dialog d;
		QCOMPARE(d.spin->value(), 6.0);
	}

	void dialogAppliesBudget()
	{
		Dialog d;
		QVERIFY(d.spin && d.apply);
		d.spin->setValue(4.0);
		d.apply->click();
		QCOMPARE(ccGui::Parameters().cloudGPUBudgetBytes, 4 * GiB);

		// back to automatic
		d.spin->setValue(0.0);
		d.apply->click();
		QCOMPARE(ccGui::Parameters().cloudGPUBudgetBytes, quint64(0));
	}

	void dialogRoundsToWholeBytes()
	{
		Dialog d;
		d.spin->setValue(0.1); // 0.1 GiB = 107374182.4 bytes
		d.apply->click();
		QCOMPARE(ccGui::Parameters().cloudGPUBudgetBytes, quint64(107374182));
	}

	void focusSelectionDefaultOff()
	{
		QCOMPARE(ccGui::ParamStruct().gpuFocusSelection, false);
		ccGui::ParamStruct params;
		params.gpuFocusSelection = true;
		params.reset();
		QCOMPARE(params.gpuFocusSelection, false);
	}

	void focusSelectionPersists()
	{
		ccGui::ParamStruct params;
		params.gpuFocusSelection = true;
		params.toPersistentSettings();

		ccGui::ParamStruct loaded;
		loaded.fromPersistentSettings();
		QCOMPARE(loaded.gpuFocusSelection, true);

		// the key is "gpuFocusSelection" in the group OpenGL
		{
			QSettings settings;
			settings.beginGroup("OpenGL");
			QCOMPARE(settings.value("gpuFocusSelection").toBool(), true);
		}

		// positive control: false is saved and loaded too
		params.gpuFocusSelection = false;
		params.toPersistentSettings();
		loaded.fromPersistentSettings();
		QCOMPARE(loaded.gpuFocusSelection, false);
	}

	void dialogAppliesFocusSelection()
	{
		Dialog     d;
		QCheckBox* box = d.dlg.findChild<QCheckBox*>("gpuFocusSelectionCheckBox");
		QVERIFY(box && d.apply);
		QCOMPARE(box->text(), QString("Focus GPU memory on the selection"));
		QVERIFY(!box->isChecked());

		box->setChecked(true);
		d.apply->click();
		QCOMPARE(ccGui::Parameters().gpuFocusSelection, true);

		box->setChecked(false);
		d.apply->click();
		QCOMPARE(ccGui::Parameters().gpuFocusSelection, false);
	}

	void dialogShowsStoredFocusSelection()
	{
		ccGui::ParamStruct params = ccGui::Parameters();
		params.gpuFocusSelection  = true;
		ccGui::Set(params);
		Dialog     d;
		QCheckBox* box = d.dlg.findChild<QCheckBox*>("gpuFocusSelectionCheckBox");
		QVERIFY(box);
		QVERIFY(box->isChecked());
	}

	void budgetLabelIsGeneric()
	{
		Dialog  d;
		QLabel* label = d.dlg.findChild<QLabel*>("cloudGPUBudgetLabel");
		QVERIFY(label);
		QCOMPARE(label->text(), QString("GPU memory budget"));
	}

	void dialogNamesTheKnownAutomaticValue()
	{
		GLTestHarness harness;
		if (!harness.create())
		{
			CC_GL_SKIP();
		}
		ccGui::ApplyCloudGPUBudget(0, harness.gl());
		const quint64 automatic = ccGui::KnownAutomaticCloudGPUBudget();
		QVERIFY(automatic > 0);

		Dialog        d;
		const QString expected = QString("Automatic (%1 GiB)").arg(static_cast<double>(automatic) / static_cast<double>(GiB), 0, 'f', 1);
		QCOMPARE(d.spin->specialValueText(), expected);
		QCOMPARE(d.spin->text(), expected);
	}
};

QTEST_MAIN(TestDisplaySettingsDlg)

#include "TestDisplaySettingsDlg.moc"
