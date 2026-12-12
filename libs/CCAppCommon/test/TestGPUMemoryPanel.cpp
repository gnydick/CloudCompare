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
#include <ccMesh.h>
#include <ccPointCloud.h>
#include <ccSubMesh.h>

// qCC_glWindow
#include <ccGuiParameters.h>

// qCC_db tests
#include <GLCacheTestAccess.h>
#include <TestWindowFocus.h>

// Qt
#include <QAction>
#include <QCheckBox>
#include <QDir>
#include <QHeaderView>
#include <QLabel>
#include <QScrollBar>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QTreeWidget>

// System
#include <memory>
#include <optional>
#include <vector>

namespace
{
	constexpr quint64 MiB = 1ull << 20;
	//! Longest wait for the panel to come on the screen (ms)
	constexpr int WaitMs = 5000;

	enum Columns
	{
		ColPlace = 0,
		ColObject,
		ColVram,
		ColState,
		ColReason
	};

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

	//! The text of 'column' in the row named 'name' ("<no row>" when none)
	QString Cell(const QTreeWidget& tree, const QString& name, int column)
	{
		for (int i = 0; i < tree.topLevelItemCount(); ++i)
		{
			if (tree.topLevelItem(i)->text(ColObject) == name)
			{
				return tree.topLevelItem(i)->text(column);
			}
		}
		return QStringLiteral("<no row>");
	}
} // namespace

class TestGPUMemoryPanel : public QObject
{
	Q_OBJECT

  private:
	QTemporaryDir                                       m_settingsDir;
	ccGui::ParamStruct                                  m_saved;
	std::uint64_t                                       m_savedLimit = 0;
	bool                                                m_savedMeshCache = true;
	ccHObject                                           m_root{"root"}; //!< the DB tree of the panel (its children are not owned)
	std::vector<std::unique_ptr<ccHObject>>             m_objects;
	std::vector<std::unique_ptr<ccGLMemoryReservation>> m_holders;

	//! Puts the object in the tree (the test keeps it)
	template <class T>
	T* addToTree(std::unique_ptr<T> object)
	{
		T* raw = object.get();
		m_root.addChild(raw, ccHObject::DP_NONE);
		m_objects.push_back(std::move(object));
		return raw;
	}

	//! A plain object, visible as a cloud or a mesh is (a plain ccHObject starts hidden)
	ccHObject* newObject(const QString& name)
	{
		ccHObject* object = addToTree(std::make_unique<ccHObject>(name));
		object->setVisible(true);
		return object;
	}

	//! A holder of 'object' with the given bytes and rank
	ccGLMemoryReservation& hold(ccHObject* object, std::uint64_t bytes, std::int64_t rank)
	{
		m_holders.push_back(std::make_unique<ccGLMemoryReservation>(ccGLProcessMemoryResidency(), object->glResidencyKey()));
		ccGLMemoryReservation& holder = *m_holders.back();
		holder.markDrawn(rank, false);
		if (bytes && !holder.resize(bytes))
		{
			qFatal("the budget must fit the test holder");
		}
		return holder;
	}

	std::function<ccHObject*()> root()
	{
		return [this]() -> ccHObject*
		{ return &m_root; };
	}

  private Q_SLOTS:
	void initTestCase()
	{
		QVERIFY(IsolateSettings(m_settingsDir));
		m_saved          = ccGui::Parameters();
		m_savedLimit     = ccGLProcessMemoryResidency().budget().limit();
		m_savedMeshCache = ccGenericMesh::IsGLCacheEnabled();
		ccGLProcessMemoryResidency().budget().setLimit(1024 * MiB);
	}

	void cleanup()
	{
		m_holders.clear(); // every reservation before the objects
		m_root.detachAllChildren();
		m_objects.clear();
		ccGLProcessMemoryResidency().budget().setLimit(1024 * MiB);
		ccGui::Set(m_saved);
		ccGLCacheTestAccess::SetMeshCacheEnabled(m_savedMeshCache);
		QSettings().remove("GPUMemoryPanel");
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

		ccGPUMemoryPanel panel(root());
		QTreeWidget*     tree = panel.findChild<QTreeWidget*>("gpuMemoryTree");
		QVERIFY(tree);
		QCOMPARE(tree->topLevelItemCount(), 2);
		QCOMPARE(Column(*tree, ColObject), QStringList({"A", "B"}));
		QCOMPARE(Column(*tree, ColVram), QStringList({"30.0 MiB", "5.0 MiB"}));
		QCOMPARE(Column(*tree, ColState), QStringList({"VRAM", "VRAM"}));
		QCOMPARE(Column(*tree, ColReason), QStringList({"", ""}));
	}

	void stateShowsRamForRefused()
	{
		ccHObject* a = newObject("A");
		ccHObject* b = newObject("B");
		hold(a, 10 * MiB, 1);
		ccGLMemoryReservation& refused = hold(b, 0, 2);
		QCOMPARE(refused.reserveFor(2048 * MiB), ccGLReserveResult::Refused);

		ccGPUMemoryPanel panel(root());
		QTreeWidget*     tree = panel.findChild<QTreeWidget*>("gpuMemoryTree");
		QCOMPARE(tree->topLevelItemCount(), 2);
		QCOMPARE(Column(*tree, ColState), QStringList({"VRAM", "RAM"}));
		QCOMPARE(Column(*tree, ColReason), QStringList({"", "Over budget"}));
	}

	void rowsSortedByRank()
	{
		ccHObject* a = newObject("seven");
		ccHObject* b = newObject("two");
		ccHObject* c = newObject("five");
		hold(a, MiB, 7);
		hold(b, MiB, 2);
		hold(c, MiB, 5);

		ccGPUMemoryPanel panel(root());
		QTreeWidget*     tree = panel.findChild<QTreeWidget*>("gpuMemoryTree");
		QCOMPARE(Column(*tree, ColObject), QStringList({"two", "five", "seven"}));
		QCOMPARE(Column(*tree, ColPlace), QStringList({"1", "2", "3"}));
	}

	void reorderWritesRanks()
	{
		ccHObject* a = newObject("a");
		ccHObject* b = newObject("b");
		ccHObject* c = newObject("c");
		hold(a, MiB, 1);
		hold(b, MiB, 2);
		hold(c, MiB, 3);

		ccGPUMemoryPanel panel(root());
		QTreeWidget*     tree = panel.findChild<QTreeWidget*>("gpuMemoryTree");
		QSignalSpy       spy(&panel, &ccGPUMemoryPanel::priorityChanged);

		panel.moveRow(2, 0); // the last row to the top
		QCOMPARE(spy.count(), 1);
		QCOMPARE(Column(*tree, ColObject), QStringList({"c", "a", "b"}));
		QCOMPARE(Column(*tree, ColPlace), QStringList({"1", "2", "3"}));
		QCOMPARE(c->getMetaData("gpuRank").toLongLong(), qlonglong(1));
		QCOMPARE(a->getMetaData("gpuRank").toLongLong(), qlonglong(2));
		QCOMPARE(b->getMetaData("gpuRank").toLongLong(), qlonglong(3));

		// the next refresh keeps the new order (before any redraw)
		panel.refresh();
		QCOMPARE(Column(*tree, ColObject), QStringList({"c", "a", "b"}));
	}

	void focusCheckBoxPersists()
	{
		ccGPUMemoryPanel panel(root());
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
		m_root.detachChild(a); // the tree no longer holds it

		ccGPUMemoryPanel panel(root());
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

		ccGPUMemoryPanel panel(root());
		QTreeWidget*     tree = panel.findChild<QTreeWidget*>("gpuMemoryTree");
		tree->setCurrentItem(tree->topLevelItem(1));
		QCOMPARE(tree->selectedItems().size(), 1);
		QTreeWidgetItem* before = tree->topLevelItem(1);

		panel.refresh();
		QCOMPARE(tree->selectedItems().size(), 1);
		QCOMPARE(tree->selectedItems().first()->text(ColObject), QString("b"));
		QCOMPARE(tree->currentItem()->text(ColObject), QString("b"));
		QCOMPARE(tree->topLevelItem(1), before); // the same row object: updated in place

		// the selected row moves: it stays selected
		b->setMetaData("gpuRank", QVariant(qlonglong(0)));
		panel.refresh();
		QCOMPARE(Column(*tree, ColObject), QStringList({"b", "a", "c"}));
		QCOMPARE(tree->selectedItems().size(), 1);
		QCOMPARE(tree->selectedItems().first()->text(ColObject), QString("b"));
	}

	void refreshKeepsScroll()
	{
		CC_NEED_DESKTOP(desktop);
		for (int i = 0; i < 60; ++i)
		{
			hold(newObject(QString("o%1").arg(i)), MiB, i + 1);
		}
		ccGPUMemoryPanel panel(root());
		panel.resize(300, 200);
		QVERIFY(ShownTestWindow::OnScreen(desktop, panel, WaitMs));
		QTreeWidget* tree   = panel.findChild<QTreeWidget*>("gpuMemoryTree");
		QScrollBar*  scroll = tree->verticalScrollBar();
		QVERIFY(scroll->maximum() > 10);
		const int value = scroll->maximum() / 2;
		scroll->setValue(value);
		QCOMPARE(scroll->value(), value);

		panel.refresh();
		QCOMPARE(scroll->value(), value);
	}

	//! The shown panel never has the keyboard focus of the desktop: a key that the person at the computer types never reaches it (#255)
	void panelTakesNoKeyboardFocus()
	{
		CC_NEED_DESKTOP(desktop);
		ccGPUMemoryPanel panel(root());
		panel.resize(300, 200);
		const std::optional<ShownTestWindow> shown = ShownTestWindow::OnScreen(desktop, panel, WaitMs);
		QVERIFY(shown);
		const QString why = shown->keyboardFocusFault();
		QVERIFY2(why.isEmpty(), qPrintable(why));
	}

	void rejectedDropWritesNothing()
	{
		ccHObject* a = newObject("a");
		ccHObject* b = newObject("b");
		hold(a, MiB, 1);
		hold(b, MiB, 2);
		ccGPUMemoryPanel panel(root());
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

	//! Every cloud and mesh of the tree has a row, drawn or not, at the bottom (owner ruling 2026-11-29);
	//! a sub-mesh is part of its parent (no row); the vertex cloud of a mesh keeps its own row (ruling 12)
	void neverDrawnObjectsHaveRowsAtTheBottom()
	{
		ccHObject* drawn = newObject("drawn");
		hold(drawn, MiB, 1);
		ccPointCloud* cloud = addToTree(std::make_unique<ccPointCloud>("cloud"));
		auto          owned = std::make_unique<ccMesh>(new ccPointCloud("vertices"));
		ccMesh*       mesh  = owned.get();
		mesh->setName("mesh");
		mesh->addChild(mesh->getAssociatedCloud()); // the mesh deletes its vertices
		mesh->addChild(new ccSubMesh(*mesh));       // and its sub-mesh
		addToTree(std::move(owned));
		QVERIFY(!cloud->getMetaData("gpuRank").isValid());

		ccGPUMemoryPanel panel(root());
		QTreeWidget*     tree = panel.findChild<QTreeWidget*>("gpuMemoryTree");
		QCOMPARE(Column(*tree, ColObject), QStringList({"drawn", "cloud", "mesh", "vertices"}));
		QCOMPARE(Column(*tree, ColPlace), QStringList({"1", "2", "3", "4"}));
		// the place is written, as at the first draw (the bottom of the list)
		ccGLMemoryResidency& residency = ccGLProcessMemoryResidency();
		QVERIFY(cloud->getMetaData("gpuRank").isValid());
		QVERIFY(mesh->getMetaData("gpuRank").toLongLong() > cloud->getMetaData("gpuRank").toLongLong());
		QCOMPARE(residency.bottomRank(), mesh->getAssociatedCloud()->getMetaData("gpuRank").toLongLong() + 1);
		QCOMPARE(Cell(*tree, "cloud", ColState), QString("RAM"));
		QCOMPARE(Cell(*tree, "cloud", ColReason), QString("Not drawn"));

		// a new cloud goes below them, and the order of the others stays
		addToTree(std::make_unique<ccPointCloud>("later"));
		panel.refresh();
		QCOMPARE(Column(*tree, ColObject), QStringList({"drawn", "cloud", "mesh", "vertices", "later"}));
	}

	//! A deleted object loses its row at the next refresh
	void deletedObjectLosesItsRow()
	{
		ccPointCloud* cloud = addToTree(std::make_unique<ccPointCloud>("gone"));
		addToTree(std::make_unique<ccPointCloud>("stays"));
		ccGPUMemoryPanel panel(root());
		QTreeWidget*     tree = panel.findChild<QTreeWidget*>("gpuMemoryTree");
		QCOMPARE(Column(*tree, ColObject), QStringList({"gone", "stays"}));

		m_root.detachChild(cloud);
		for (auto it = m_objects.begin(); it != m_objects.end(); ++it)
		{
			if (it->get() == cloud)
			{
				m_objects.erase(it);
				break;
			}
		}
		panel.refresh();
		QCOMPARE(Column(*tree, ColObject), QStringList({"stays"}));
	}

	//! A pinned holder (the material textures, B-4, #122) has no row; its bytes are in the total in use
	void pinnedHolderHasNoRow()
	{
		ccHObject* object = newObject("T");
		m_holders.push_back(std::make_unique<ccGLMemoryReservation>(ccGLProcessMemoryResidency(), object->glResidencyKey()));
		ccGLMemoryReservation& pinned = *m_holders.back();
		pinned.setPinned(true);
		QCOMPARE(pinned.reserveFor(10 * MiB), ccGLReserveResult::Taken);

		ccGPUMemoryPanel panel(root());
		QTreeWidget*     tree   = panel.findChild<QTreeWidget*>("gpuMemoryTree");
		QLabel*          header = panel.findChild<QLabel*>("gpuMemoryHeaderLabel");
		QVERIFY(tree && header);
		QCOMPARE(tree->topLevelItemCount(), 0);
		QVERIFY2(header->text().endsWith("in use 10.0 MiB"), qPrintable(header->text()));

		// positive control: unpinned, the same holder has its row
		pinned.setPinned(false);
		panel.refresh();
		QCOMPARE(Column(*tree, ColObject), QStringList({"T"}));
	}

	//! The reason of a RAM row: each value in its case (#112: Over budget, GPU error, GPU copy off, Not drawn, No fast path)
	void reasonOfEachCase()
	{
		// over budget: released for a more important object (the eviction request), the asker evicting
		ccHObject*             released = newObject("released");
		ccHObject*             asker    = newObject("asker");
		ccGLMemoryReservation& target   = hold(released, 600 * MiB, 10);
		ccGLMemoryReservation& high     = hold(asker, 0, 1);
		QCOMPARE(high.reserveFor(600 * MiB), ccGLReserveResult::Evicting);
		QVERIFY(target.evictRequested());
		target.clear();

		// GPU error: the GL allocation failed
		ccHObject* failed = newObject("failed");
		hold(failed, 0, 11).markAllocationFailed();

		// no fast path: drawn, and its draw asked for no GPU byte; or a draw that used no GPU buffer
		ccHObject* noCopy = newObject("no copy");
		hold(noCopy, 0, 12);
		ccHObject*             slow     = newObject("slow");
		ccGLMemoryReservation& slowHold = hold(slow, 0, 14);
		QCOMPARE(slowHold.reserveFor(2048 * MiB), ccGLReserveResult::Refused); // an older reason
		slowHold.markNoFastPath();                                             // the latest one

		// not drawn: hidden (with a drawn holder), and a cloud never drawn
		ccHObject* hidden = newObject("hidden");
		hold(hidden, 0, 13);
		hidden->setVisible(false);
		addToTree(std::make_unique<ccPointCloud>("never drawn"));

		ccGPUMemoryPanel panel(root());
		QTreeWidget*     tree = panel.findChild<QTreeWidget*>("gpuMemoryTree");
		QCOMPARE(Cell(*tree, "released", ColState), QString("RAM"));
		QCOMPARE(Cell(*tree, "released", ColReason), QString("Over budget"));
		QCOMPARE(Cell(*tree, "asker", ColReason), QString("Over budget"));
		QCOMPARE(Cell(*tree, "failed", ColState), QString("RAM"));
		QCOMPARE(Cell(*tree, "failed", ColReason), QString("GPU error"));
		QCOMPARE(Cell(*tree, "no copy", ColReason), QString("No fast path"));
		QCOMPARE(Cell(*tree, "slow", ColState), QString("RAM"));
		QCOMPARE(Cell(*tree, "slow", ColReason), QString("No fast path"));
		QCOMPARE(Cell(*tree, "hidden", ColReason), QString("Not drawn"));
		QCOMPARE(Cell(*tree, "never drawn", ColReason), QString("Not drawn"));

		// the setting that turns off the GPU copies of clouds ("use VBOs"), and the mesh cache switch
		ccGui::ParamStruct params = ccGui::Parameters();
		params.useVBOs            = false;
		ccGui::Set(params);
		auto    owned = std::make_unique<ccMesh>(new ccPointCloud("mesh vertices"));
		ccMesh* mesh  = owned.get();
		mesh->setName("mesh");
		mesh->addChild(mesh->getAssociatedCloud()); // the mesh deletes its vertices
		addToTree(std::move(owned));
		panel.refresh();
		QCOMPARE(Cell(*tree, "never drawn", ColReason), QString("GPU copy off"));
		QCOMPARE(Cell(*tree, "mesh", ColReason), QString("Not drawn")); // positive control: the mesh cache is on
		ccGLCacheTestAccess::SetMeshCacheEnabled(false);
		panel.refresh();
		QCOMPARE(Cell(*tree, "mesh", ColReason), QString("GPU copy off"));
	}

	//! The reason column is hidden by default; the header's right-click menu shows it; the choice persists
	void reasonColumnHiddenByDefaultAndPersists()
	{
		{
			ccGPUMemoryPanel panel(root());
			QTreeWidget*     tree   = panel.findChild<QTreeWidget*>("gpuMemoryTree");
			QAction*         action = panel.findChild<QAction*>("gpuMemoryReasonAction");
			QVERIFY(tree && action);
			QCOMPARE(tree->headerItem()->text(ColReason), QString("Reason"));
			QVERIFY(tree->isColumnHidden(ColReason));
			QVERIFY(!action->isChecked());
			// the action is the right-click menu of the header
			QCOMPARE(tree->header()->contextMenuPolicy(), Qt::ActionsContextMenu);
			QVERIFY(tree->header()->actions().contains(action));

			action->trigger();
			QVERIFY(!tree->isColumnHidden(ColReason));
		}
		{
			// a new panel (the next start of the application) keeps the choice
			ccGPUMemoryPanel panel(root());
			QTreeWidget*     tree   = panel.findChild<QTreeWidget*>("gpuMemoryTree");
			QAction*         action = panel.findChild<QAction*>("gpuMemoryReasonAction");
			QVERIFY(!tree->isColumnHidden(ColReason));
			QVERIFY(action->isChecked());
			action->trigger();
			QVERIFY(tree->isColumnHidden(ColReason));
		}
		{
			ccGPUMemoryPanel panel(root());
			QVERIFY(panel.findChild<QTreeWidget*>("gpuMemoryTree")->isColumnHidden(ColReason));
		}
	}
};

QTEST_MAIN(TestGPUMemoryPanel)

#include "TestGPUMemoryPanel.moc"
