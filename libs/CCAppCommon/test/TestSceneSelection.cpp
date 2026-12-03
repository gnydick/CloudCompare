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
// #          COPYRIGHT: CloudCompare project                               #
// #                                                                        #
// ##########################################################################

// The selection of a scene tree, read from the 'selected' flags (#221): the functions that ccViewer uses to
// select, to read the selection and to delete the selected entities (no GL, no window)

#include <ccSceneSelection.h>

// qCC_db
#include <ccHObject.h>

// Qt
#include <QTest>

// system
#include <memory>

namespace
{
	//! An entity that counts its deletion
	class CountedObject : public ccHObject
	{
	  public:
		CountedObject(const QString& name, int& deleted)
		    : ccHObject(name)
		    , m_deleted(deleted)
		{
		}

		~CountedObject() override
		{
			++m_deleted;
		}

	  private:
		int& m_deleted;
	};

	//! root > { a > { a1 }, b }
	struct Tree
	{
		int                        deleted = 0;
		std::unique_ptr<ccHObject> root    = std::make_unique<ccHObject>("root");
		ccHObject*                 a       = new CountedObject("a", deleted);
		ccHObject*                 a1      = new CountedObject("a1", deleted);
		ccHObject*                 b       = new CountedObject("b", deleted);

		Tree()
		{
			root->addChild(a);
			a->addChild(a1);
			root->addChild(b);
		}
	};
} // namespace

class TestSceneSelection : public QObject
{
	Q_OBJECT

  private Q_SLOTS:
	void noRootGivesNoSelection()
	{
		QVERIFY(ccSceneSelection::Selected(nullptr).empty());
		QCOMPARE(ccSceneSelection::First(nullptr), nullptr);
		ccSceneSelection::SelectOnly(nullptr, nullptr);
		QCOMPARE(ccSceneSelection::DeleteSelectedBelow(nullptr), 0u);
	}

	void selectedReadsTheFlags()
	{
		Tree tree;
		QVERIFY(ccSceneSelection::Selected(tree.root.get()).empty());
		QCOMPARE(ccSceneSelection::First(tree.root.get()), nullptr);

		tree.b->setSelected(true);
		tree.a1->setSelected(true);
		const ccHObject::Container selected = ccSceneSelection::Selected(tree.root.get());
		QCOMPARE(selected.size(), size_t(2));
		QCOMPARE(selected[0], tree.a1); // the order of the tree
		QCOMPARE(selected[1], tree.b);
		QCOMPARE(ccSceneSelection::First(tree.root.get()), tree.a1);

		tree.root->setSelected(true);
		QCOMPARE(ccSceneSelection::First(tree.root.get()), tree.root.get()); // the root is in the tree
	}

	void selectOnlyLeavesOneSelectedEntity()
	{
		Tree tree;
		tree.a->setSelected(true);
		tree.a1->setSelected(true);

		ccSceneSelection::SelectOnly(tree.root.get(), tree.b);
		const ccHObject::Container selected = ccSceneSelection::Selected(tree.root.get());
		QCOMPARE(selected.size(), size_t(1));
		QCOMPARE(selected[0], tree.b);

		ccSceneSelection::SelectOnly(tree.root.get(), nullptr);
		QVERIFY(ccSceneSelection::Selected(tree.root.get()).empty());
	}

	//! #221: after the delete of the selected entity, the selection read gives no entity
	void deleteSelectedLeavesNoSelection()
	{
		Tree tree;
		ccSceneSelection::SelectOnly(tree.root.get(), tree.b);
		QCOMPARE(ccSceneSelection::First(tree.root.get()), tree.b); // the control: the read sees the entity before

		QCOMPARE(ccSceneSelection::DeleteSelectedBelow(tree.root.get()), 1u);
		QCOMPARE(tree.deleted, 1);
		QCOMPARE(tree.root->getChildrenNumber(), 1u);
		QCOMPARE(tree.root->getChild(0), tree.a);
		QCOMPARE(ccSceneSelection::First(tree.root.get()), nullptr);
		QVERIFY(ccSceneSelection::Selected(tree.root.get()).empty());
	}

	void deleteSelectedTakesTheChildren()
	{
		Tree tree;
		tree.a->setSelected(true);
		tree.a1->setSelected(true); // deleted with its parent: counted once

		QCOMPARE(ccSceneSelection::DeleteSelectedBelow(tree.root.get()), 1u);
		QCOMPARE(tree.deleted, 2); // a and a1
		QCOMPARE(tree.root->getChildrenNumber(), 1u);
		QCOMPARE(tree.root->getChild(0), tree.b);
		QVERIFY(ccSceneSelection::Selected(tree.root.get()).empty());
	}

	void deleteSelectedKeepsASelectedRoot()
	{
		Tree tree;
		tree.root->setSelected(true);
		tree.b->setSelected(true);

		QCOMPARE(ccSceneSelection::DeleteSelectedBelow(tree.root.get()), 1u);
		QCOMPARE(tree.deleted, 1); // b only
		QCOMPARE(tree.root->getChildrenNumber(), 1u);
		QCOMPARE(ccSceneSelection::First(tree.root.get()), tree.root.get());
	}

	void deleteWithNoSelectionDeletesNothing()
	{
		Tree tree;
		QCOMPARE(ccSceneSelection::DeleteSelectedBelow(tree.root.get()), 0u);
		QCOMPARE(tree.deleted, 0);
		QCOMPARE(tree.root->getChildrenNumber(), 2u);
	}
};

QTEST_APPLESS_MAIN(TestSceneSelection)

#include "TestSceneSelection.moc"
