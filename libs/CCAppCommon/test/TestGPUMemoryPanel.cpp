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

// The "GPU memory" panel (#112). No GL: the holders are reservations on the process residency.

// CCAppCommon
#include <ccGPUMemoryPanel.h>

// qCC_db
#include <ccGLMemoryResidency.h>
#include <ccHObject.h>

// qCC_glWindow
#include <ccGuiParameters.h>

// Qt
#include <QCheckBox>
#include <QDir>
#include <QDropEvent>
#include <QMimeData>
#include <QScrollBar>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QTreeWidget>

// System
#include <map>
#include <memory>
#include <vector>

namespace
{
	constexpr quint64 MiB = 1ull << 20;

	bool IsolateSettings(const QTemporaryDir& dir)
	{
		if (!dir.isValid())
		{
			return false;
		}
		QCoreApplication::setOrganizationName("CCTestGPUMemoryPanel");
		QCoreApplication::setApplicationName("TestGPUMemoryPanel");
		QSettings::setDefaultFormat(QSettings::IniFormat);
		QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir.path());
		return QDir::fromNativeSeparators(QSettings().fileName()).startsWith(QDir::fromNativeSeparators(dir.path()));
	}

	QStringList Column(const QTreeWidget& tree, int column)
	{
		QStringList out;
		for (int i = 0; i < tree.topLevelItemCount(); ++i)
		{
			out << tree.topLevelItem(i)->text(column);
		}
		return out;
	}
} // namespace

class TestGPUMemoryPanel : public QObject
{
	Q_OBJECT

  private:
	QTemporaryDir                                  m_settingsDir;
	ccGui::ParamStruct                             m_saved;
	std::uint64_t                                  m_savedLimit = 0;
	std::vector<std::unique_ptr<ccHObject>>        m_objects;
	std::map<unsigned, ccHObject*>                 m_byId;
	std::vector<std::unique_ptr<ccGLMemoryReservation>> m_holders;

	ccHObject* newObject(const QString& name)
	{
		m_objects.push_back(std::make_unique<ccHObject>(name));
		ccHObject* object          = m_objects.back().get();
		m_byId[object->getUniqueID()] = object;
		return object;
	}

	//! A holder of 'object' with the given bytes and rank
	ccGLMemoryReservation& hold(ccHObject* object, std::uint64_t bytes, std::int64_t rank)
	{
		m_holders.push_back(std::make_unique<ccGLMemoryReservation>(ccGLProcessMemoryResidency(), object->getUniqueID()));
		ccGLMemoryReservation& holder = *m_holders.back();
		holder.markDrawn(rank, false);
		if (bytes && !holder.resize(bytes))
		{
			qFatal("the budget must fit the test holder");
		}
		return holder;
	}

	std::function<ccHObject*(unsigned)> lookup()
	{
		return [this](unsigned id) -> ccHObject*
		{
			auto it = m_byId.find(id);
			return it == m_byId.end() ? nullptr : it->second;
		};
	}

  private Q_SLOTS:
	void initTestCase()
	{
		QVERIFY(IsolateSettings(m_settingsDir));
		m_saved      = ccGui::Parameters();
		m_savedLimit = ccGLProcessMemoryResidency().budget().limit();
		ccGLProcessMemoryResidency().budget().setLimit(1024 * MiB);
	}

	void cleanup()
	{
		m_holders.clear(); // every reservation before the objects
		m_byId.clear();
		m_objects.clear();
		ccGLProcessMemoryResidency().budget().setLimit(1024 * MiB);
		ccGui::Set(m_saved);
	}

	void cleanupTestCase()
	{
		ccGLProcessMemoryResidency().budget().setLimit(m_savedLimit);
	}

	void listsOneRowPerObject()
	{
		ccHObject* a = newObject("A");
		ccHObject* b = newObject("B");
		hold(a, 10 * MiB, 1);
		hold(a, 20 * MiB, 1); // a second holder of the same object (a sub-mesh)
		hold(b, 5 * MiB, 2);

		ccGPUMemoryPanel panel(lookup());
		QTreeWidget*     tree = panel.findChild<QTreeWidget*>("gpuMemoryTree");
		QVERIFY(tree);
		QCOMPARE(tree->topLevelItemCount(), 2);
		QCOMPARE(Column(*tree, 1), QStringList({"A", "B"}));
		QCOMPARE(Column(*tree, 2), QStringList({"30.0 MiB", "5.0 MiB"}));
		QCOMPARE(Column(*tree, 3), QStringList({"Resident", "Resident"}));
	}

	void stateShowsFromRamForRefused()
	{
		ccHObject* a = newObject("A");
		ccHObject* b = newObject("B");
		hold(a, 10 * MiB, 1);
		ccGLMemoryReservation& refused = hold(b, 0, 2);
		QCOMPARE(refused.reserveFor(2048 * MiB), ccGLReserveResult::Refused);

		ccGPUMemoryPanel panel(lookup());
		QTreeWidget*     tree = panel.findChild<QTreeWidget*>("gpuMemoryTree");
		QCOMPARE(tree->topLevelItemCount(), 2);
		QCOMPARE(Column(*tree, 3), QStringList({"Resident", "From RAM"}));
	}

	void rowsSortedByRank()
	{
		ccHObject* a = newObject("seven");
		ccHObject* b = newObject("two");
		ccHObject* c = newObject("five");
		hold(a, MiB, 7);
		hold(b, MiB, 2);
		hold(c, MiB, 5);

		ccGPUMemoryPanel panel(lookup());
		QTreeWidget*     tree = panel.findChild<QTreeWidget*>("gpuMemoryTree");
		QCOMPARE(Column(*tree, 1), QStringList({"two", "five", "seven"}));
		QCOMPARE(Column(*tree, 0), QStringList({"1", "2", "3"}));
	}

	void reorderWritesRanks()
	{
		ccHObject* a = newObject("a");
		ccHObject* b = newObject("b");
		ccHObject* c = newObject("c");
		hold(a, MiB, 1);
		hold(b, MiB, 2);
		hold(c, MiB, 3);

		ccGPUMemoryPanel panel(lookup());
		QTreeWidget*     tree = panel.findChild<QTreeWidget*>("gpuMemoryTree");
		QSignalSpy       spy(&panel, &ccGPUMemoryPanel::priorityChanged);

		panel.moveRow(2, 0); // the last row to the top
		QCOMPARE(spy.count(), 1);
		QCOMPARE(Column(*tree, 1), QStringList({"c", "a", "b"}));
		QCOMPARE(Column(*tree, 0), QStringList({"1", "2", "3"}));
		QCOMPARE(c->getMetaData("gpuRank").toLongLong(), qlonglong(1));
		QCOMPARE(a->getMetaData("gpuRank").toLongLong(), qlonglong(2));
		QCOMPARE(b->getMetaData("gpuRank").toLongLong(), qlonglong(3));

		// the next refresh keeps the new order (before any redraw)
		panel.refresh();
		QCOMPARE(Column(*tree, 1), QStringList({"c", "a", "b"}));
	}

	void focusCheckBoxPersists()
	{
		ccGPUMemoryPanel panel(lookup());
		QCheckBox*       box = panel.findChild<QCheckBox*>("gpuFocusSelectionCheckBox");
		QVERIFY(box);
		QVERIFY(!box->isChecked());
		QVERIFY(!ccGui::Parameters().gpuFocusSelection);

		box->setChecked(true);
		QVERIFY(ccGui::Parameters().gpuFocusSelection);
		{
			QSettings settings;
			settings.beginGroup("OpenGL");
			QCOMPARE(settings.value("gpuFocusSelection").toBool(), true);
		}

		box->setChecked(false);
		QVERIFY(!ccGui::Parameters().gpuFocusSelection);
		{
			QSettings settings;
			settings.beginGroup("OpenGL");
			QCOMPARE(settings.value("gpuFocusSelection").toBool(), false);
		}
	}

	void unknownOwnerIsSkipped()
	{
		ccHObject* a = newObject("A");
		hold(a, MiB, 1);
		m_byId.erase(a->getUniqueID()); // the lookup finds nothing

		ccGPUMemoryPanel panel(lookup());
		QTreeWidget*     tree = panel.findChild<QTreeWidget*>("gpuMemoryTree");
		QCOMPARE(tree->topLevelItemCount(), 0);
	}
	void refreshKeepsSelection()
	{
		ccHObject* a = newObject("a");
		ccHObject* b = newObject("b");
		ccHObject* c = newObject("c");
		hold(a, MiB, 1);
		hold(b, MiB, 2);
		hold(c, MiB, 3);

		ccGPUMemoryPanel panel(lookup());
		QTreeWidget*     tree = panel.findChild<QTreeWidget*>("gpuMemoryTree");
		tree->setCurrentItem(tree->topLevelItem(1));
		QCOMPARE(tree->selectedItems().size(), 1);
		QTreeWidgetItem* before = tree->topLevelItem(1);

		panel.refresh();
		QCOMPARE(tree->selectedItems().size(), 1);
		QCOMPARE(tree->selectedItems().first()->text(1), QString("b"));
		QCOMPARE(tree->currentItem()->text(1), QString("b"));
		QCOMPARE(tree->topLevelItem(1), before); // the same row object: updated in place

		// the selected row moves: it stays selected
		b->setMetaData("gpuRank", QVariant(qlonglong(0)));
		panel.refresh();
		QCOMPARE(Column(*tree, 1), QStringList({"b", "a", "c"}));
		QCOMPARE(tree->selectedItems().size(), 1);
		QCOMPARE(tree->selectedItems().first()->text(1), QString("b"));
	}

	void refreshKeepsScroll()
	{
		for (int i = 0; i < 60; ++i)
		{
			hold(newObject(QString("o%1").arg(i)), MiB, i + 1);
		}
		ccGPUMemoryPanel panel(lookup());
		panel.resize(300, 200);
		panel.show();
		QVERIFY(QTest::qWaitForWindowExposed(&panel));
		QTreeWidget* tree   = panel.findChild<QTreeWidget*>("gpuMemoryTree");
		QScrollBar*  scroll = tree->verticalScrollBar();
		QVERIFY(scroll->maximum() > 10);
		const int value = scroll->maximum() / 2;
		scroll->setValue(value);
		QCOMPARE(scroll->value(), value);

		panel.refresh();
		QCOMPARE(scroll->value(), value);
	}

	void rejectedDropWritesNothing()
	{
		ccHObject* a = newObject("a");
		ccHObject* b = newObject("b");
		hold(a, MiB, 1);
		hold(b, MiB, 2);
		ccGPUMemoryPanel panel(lookup());
		QSignalSpy       spy(&panel, &ccGPUMemoryPanel::priorityChanged);

		// a drop that Qt rejects writes nothing and signals nothing
		panel.finishDrop(false);
		QCOMPARE(spy.count(), 0);
		QVERIFY(!a->getMetaData("gpuRank").isValid());

		// an accepted drop applies the row order once
		panel.finishDrop(true);
		QCOMPARE(spy.count(), 1);
		QCOMPARE(a->getMetaData("gpuRank").toLongLong(), qlonglong(1));
	}
};

QTEST_MAIN(TestGPUMemoryPanel)

#include "TestGPUMemoryPanel.moc"
